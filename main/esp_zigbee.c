#include "esp_zigbee.h"

#include "ha/esp_zigbee_ha_standard.h"
#include "zcl/esp_zigbee_zcl_command.h"
#include "zcl/esp_zigbee_zcl_power_config.h"
#include "zb_ota.h"
#include "zb_util.h"

#include "common.h"
#include "tools.h"
#include "leds_status.h"
#include "airWick.h"

#ifdef USE_BATTERY_MOD
#include "battery.h"
#endif

static const char *TAG = "ESP_ZB";

bool zb_connected = false;

/* ZBOSS poll-control API (libzboss_stack.ed). Declared here instead of including
 * zboss_api.h, which clashes with the esp-zigbee-lib headers. zb_time_t is 64-bit. */
extern void zb_zdo_pim_set_long_poll_interval(uint64_t ms);
extern void zb_zdo_pim_start_turbo_poll_continuous(uint64_t turbo_poll_timeout_ms);
extern void zb_zdo_pim_turbo_poll_continuous_leave(uint8_t param);
extern void zb_zdo_pim_permit_turbo_poll(bool permit);

static void bdb_start_top_level_commissioning_cb(uint8_t mode_mask) {
  ESP_RETURN_ON_FALSE(esp_zb_bdb_start_top_level_commissioning(mode_mask) == ESP_OK, , TAG, "Failed to start Zigbee commissioning");
}

/* Stay awake from start-up until the first (re)join result, so the join is not slowed
 * down by light sleep and its outcome shows up in the USB log. */
#ifdef CONFIG_PM_ENABLE
static esp_pm_lock_handle_t join_pm_lock = NULL;
static bool join_pm_lock_held = false;
#endif

static void stay_awake(bool awake) {
#ifdef CONFIG_PM_ENABLE
  if (join_pm_lock == NULL &&
      esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "zb_join", &join_pm_lock) != ESP_OK) {
    return;
  }
  if (awake && !join_pm_lock_held) {
    esp_pm_lock_acquire(join_pm_lock);
    join_pm_lock_held = true;
  } else if (!awake && join_pm_lock_held) {
    esp_pm_lock_release(join_pm_lock);
    join_pm_lock_held = false;
  }
#endif
}

static void start_fast_poll(void);

/* Recovery after a failed (re)join.
 * DEVICE_REBOOT/FIRST_START with an error does not always mean "off the network": at
 * boot the first rejoin attempt can fail while the stack's fallback attempt succeeds a
 * moment later (the device announces itself). Other times, e.g. after losing the parent,
 * the stack gives up and does nothing more, so a sleepy device stays silent until it is
 * power-cycled. So: check esp_zb_bdb_dev_joined() a little later; if still off the
 * network, wait (doubling across restarts, kept in RTC memory) and restart the chip,
 * which is what reinserting the battery does. */
#define RESTART_MAGIC 0xA1B2C3D4u
static RTC_NOINIT_ATTR uint32_t restart_magic;
static RTC_NOINIT_ATTR uint32_t restart_delay_ms;

static void connection_check_cb(uint8_t restart_due);

static void network_online(void) {
  zb_connected = true;
  restart_magic = 0;
  esp_zb_scheduler_alarm_cancel(connection_check_cb, 0);
  esp_zb_scheduler_alarm_cancel(connection_check_cb, 1);
  stay_awake(false);
  start_fast_poll();
}

static void connection_check_cb(uint8_t restart_due) {
  if (esp_zb_bdb_dev_joined()) {
    ESP_LOGI(TAG, "On the network (short address 0x%04hx)", esp_zb_get_short_address());
    network_online();
    return;
  }
  if (restart_due) {
    ESP_LOGW(TAG, "Still off the network, restarting");
    esp_restart();
  }
  if (restart_magic != RESTART_MAGIC || esp_reset_reason() == ESP_RST_POWERON) {
    restart_delay_ms = RESTART_DELAY_MIN_MS;
  } else if (restart_delay_ms < RESTART_DELAY_MAX_MS) {
    restart_delay_ms = restart_delay_ms * 2 > RESTART_DELAY_MAX_MS ? RESTART_DELAY_MAX_MS : restart_delay_ms * 2;
  }
  restart_magic = RESTART_MAGIC;
  ESP_LOGW(TAG, "Off the network, restart in %" PRIu32 " s unless it rejoins", restart_delay_ms / 1000);
  esp_zb_scheduler_alarm(connection_check_cb, 1, restart_delay_ms);
}

static void restore_long_poll_cb(uint8_t param) {
  (void)param;
  zb_zdo_pim_turbo_poll_continuous_leave(0);
  zb_zdo_pim_set_long_poll_interval(LONG_POLL_INTERVAL_MS);
  ESP_LOGI(TAG, "Fast poll finished, long poll interval %d ms", LONG_POLL_INTERVAL_MS);
}

/* Poll often for a while so the coordinator can interview the device. Turbo poll
 * (adaptive, sub-second) does the heavy lifting; the shorter long poll is a floor
 * in case turbo poll backs off. */
static void start_fast_poll(void) {
  zb_zdo_pim_set_long_poll_interval(FAST_POLL_INTERVAL_MS);
  zb_zdo_pim_permit_turbo_poll(true);
  zb_zdo_pim_start_turbo_poll_continuous(FAST_POLL_DURATION_MS);
  esp_zb_scheduler_alarm_cancel(restore_long_poll_cb, 0);
  esp_zb_scheduler_alarm(restore_long_poll_cb, 0, FAST_POLL_DURATION_MS);
  ESP_LOGI(TAG, "Fast poll %d ms for %d s", FAST_POLL_INTERVAL_MS, FAST_POLL_DURATION_MS / 1000);
}

void esp_zb_app_signal_handler(esp_zb_app_signal_t *signal_struct) {

  uint32_t *p_sg_p = signal_struct->p_app_signal;
  esp_err_t err_status = signal_struct->esp_err_status;
  esp_zb_app_signal_type_t sig_type = *p_sg_p;
  esp_zb_zdo_signal_leave_params_t *leave_params = NULL;

  switch (sig_type) {
  case ESP_ZB_ZDO_SIGNAL_SKIP_STARTUP:
    ESP_LOGI(TAG, "Initialize Zigbee stack");
    esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_INITIALIZATION);
    break;
  case ESP_ZB_BDB_SIGNAL_DEVICE_FIRST_START:
  case ESP_ZB_BDB_SIGNAL_DEVICE_REBOOT:
    if (err_status == ESP_OK) {
      // ESP_LOGI(TAG, "Deferred driver initialization %s", deferred_driver_init() ? "failed" : "successful");
      ESP_LOGI(TAG, "Device started up in %s factory-reset mode", esp_zb_bdb_is_factory_new() ? "" : "non");
      if (esp_zb_bdb_is_factory_new()) {
        ESP_LOGI(TAG, "Start network steering");
        zb_connected = false;

        if (ledTaskHandle != NULL){
          vTaskDelete(ledTaskHandle);
          ledTaskHandle = NULL;
        }
        xTaskCreate(led_task, "led_task", 4096, NULL, 3, &ledTaskHandle);

        esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_STEERING);
      } else {
        ESP_LOGI(TAG, "Device rebooted");
        network_online();
      }
    } else {
      /* (Re)join reported a failure: confirm the real state a bit later, see connection_check_cb(). */
      ESP_LOGW(TAG, "Failed to initialize Zigbee stack (status: %s)", esp_err_to_name(err_status));
      zb_connected = false;
      stay_awake(false);
      esp_zb_scheduler_alarm_cancel(connection_check_cb, 0);
      esp_zb_scheduler_alarm_cancel(connection_check_cb, 1);
      esp_zb_scheduler_alarm(connection_check_cb, 0, REJOIN_CHECK_DELAY_MS);
    }
    break;
  case ESP_ZB_BDB_SIGNAL_STEERING:
    if (err_status == ESP_OK) {
      network_online();
      // if (ledTaskHandle != NULL){
      //   vTaskDelete(ledTaskHandle);
      //   ledTaskHandle = NULL;
      // }
      esp_zb_ieee_addr_t extended_pan_id;
      esp_zb_get_extended_pan_id(extended_pan_id);
      ESP_LOGI(TAG, "Joined network successfully (Extended PAN ID: %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x, PAN ID: 0x%04hx, Channel:%d, Short Address: 0x%04hx)",
               extended_pan_id[7], extended_pan_id[6], extended_pan_id[5], extended_pan_id[4],
               extended_pan_id[3], extended_pan_id[2], extended_pan_id[1], extended_pan_id[0],
               esp_zb_get_pan_id(), esp_zb_get_current_channel(), esp_zb_get_short_address());
    } else {
      ESP_LOGI(TAG, "Network steering was not successful (status: %s)", esp_err_to_name(err_status));
      esp_zb_scheduler_alarm((esp_zb_callback_t)bdb_start_top_level_commissioning_cb, ESP_ZB_BDB_MODE_NETWORK_STEERING, 1000);
      zb_connected = false;
      if (ledTaskHandle == NULL){
        xTaskCreate(led_task, "led_task", 4096, NULL, 3, &ledTaskHandle);
      }
    }
    break;
  case ESP_ZB_ZDO_SIGNAL_LEAVE:
    leave_params = (esp_zb_zdo_signal_leave_params_t *)esp_zb_app_signal_get_params(p_sg_p);
    if (leave_params->leave_type == ESP_ZB_NWK_LEAVE_TYPE_RESET) {
      ESP_LOGI(TAG, "Reset device");
      esp_zb_factory_reset();
    }
    break;
  case ESP_ZB_COMMON_SIGNAL_CAN_SLEEP:
    ESP_LOGI(TAG, "Zigbee can sleep");
#ifdef USE_BATTERY_MOD
    // if( (millis() - last_battery_measurement_time) > 30000){
    {
      /* First measurement as soon as we are on the network, then every READ_BATT_INTERVAL,
       * instead of waiting a full interval after power-up. */
      static bool battery_measured_once = false;
      bool first = zb_connected && !battery_measured_once;
      if (first || (millis() - last_battery_measurement_time) > MINUTES_TO_MS(READ_BATT_INTERVAL)) {
        battery_measured_once = true;
        batteryUpdate();
      }
    }
    if(autoSpray && (millis() - last_spray_time) > MINUTES_TO_MS(spray_interval)){
      last_spray_time = millis();
      airWickSpray();
    }
#endif
    esp_zb_sleep_now();
    break;
  case ESP_ZB_NLME_STATUS_INDICATION: {
    /* Network-layer failure report (e.g. 0x09 parent link failure, 0x11 bad frame counter). */
    esp_zb_zdo_signal_nwk_status_indication_params_t *nwk_status =
        (esp_zb_zdo_signal_nwk_status_indication_params_t *)esp_zb_app_signal_get_params(p_sg_p);
    ESP_LOGW(TAG, "NLME status indication: status 0x%02x, address 0x%04hx, unknown command 0x%02x",
             nwk_status->status, nwk_status->network_addr, nwk_status->unknown_command_id);
    break;
  }
  default:
    ESP_LOGI(TAG, "ZDO signal: %s (0x%x), status: %s", esp_zb_zdo_signal_to_string(sig_type), sig_type, esp_err_to_name(err_status));
    break;
  }
}

static esp_err_t zb_attribute_handler(const esp_zb_zcl_set_attr_value_message_t *message) {

  esp_err_t ret = ESP_OK;
  bool state = 0;

  ESP_RETURN_ON_FALSE(message, ESP_FAIL, TAG, "Empty message");
  ESP_RETURN_ON_FALSE(message->info.status == ESP_ZB_ZCL_STATUS_SUCCESS, ESP_ERR_INVALID_ARG, TAG, "Received message: error status(%d)",
                      message->info.status);
  ESP_LOGI(TAG, "Received message: endpoint(%d), cluster(0x%x), attribute(0x%x), data size(%d)", message->info.dst_endpoint, message->info.cluster,
           message->attribute.id, message->attribute.data.size);

  if (message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF) {
    if (message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID && message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL) {
      state = *(bool *)message->attribute.data.value;
    }
  }

  if (message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ANALOG_OUTPUT && message->attribute.id == ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_PRESENT_VALUE_ID){
    int new_interval = *(float *)message->attribute.data.value;
    
    ESP_LOGW(TAG,"NEW spray interval %d", new_interval);
    if (new_interval == 0){
      autoSpray = false;
    }
    spray_interval = new_interval;
    airWickWriteInterval();
    // esp_zb_zcl_set_attribute_val(HA_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_ANALOG_OUTPUT, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE, ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_PRESENT_VALUE_ID, &new_val, false);
  }

  return ret;
}

static esp_err_t zb_privileged_cmd_handler(const esp_zb_zcl_privilege_command_message_t *message) {
  // Check if cluster and command correspond to "ON_OFF TOGGLE" command
  if (message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF && message->info.command.id == ESP_ZB_ZCL_CMD_ON_OFF_TOGGLE_ID) {
    ESP_LOGI(TAG, "Spray command received");
    airWickSpray();
  } else {
    ESP_LOGE(TAG, "bad command in zb_privileged_cmd_handler");
  }
  return ESP_OK;
}

static esp_err_t zb_action_handler(esp_zb_core_action_callback_id_t callback_id, const void *message) {

  esp_err_t ret = ESP_OK;
  switch (callback_id) {
  case ESP_ZB_CORE_SET_ATTR_VALUE_CB_ID:
    ESP_LOGW(TAG, "Receive Zigbee attr action(0x%x) callback", callback_id);
    ret = zb_attribute_handler((esp_zb_zcl_set_attr_value_message_t *)message);
    break;
  case ESP_ZB_CORE_OTA_UPGRADE_VALUE_CB_ID:
    ret = zb_ota_upgrade_status_handler(*(esp_zb_zcl_ota_upgrade_value_message_t *)message);
    break;
  case ESP_ZB_CORE_OTA_UPGRADE_QUERY_IMAGE_RESP_CB_ID:
    ret = zb_ota_upgrade_query_image_resp_handler(*(esp_zb_zcl_ota_upgrade_query_image_resp_message_t *)message);
    break;
  case ESP_ZB_CORE_CMD_PRIVILEGE_COMMAND_REQ_CB_ID:
    ESP_LOGW(TAG, "Receive Zigbee PRIVILEGE_COMMAND_REQ (0x%x) callback", ESP_ZB_CORE_CMD_PRIVILEGE_COMMAND_REQ_CB_ID);
    ret = zb_privileged_cmd_handler(message);
    break;
  case ESP_ZB_CORE_CMD_DEFAULT_RESP_CB_ID:
    ESP_LOGW(TAG, "Receive Zigbee default response(0x%x) callback", callback_id);
    break;
  case ESP_ZB_CORE_BASIC_RESET_TO_FACTORY_RESET_CB_ID:
    ESP_LOGW(TAG, "Receive Zigbee Reset comand");
    airWickClearCounter();
    float n_count = (float)spray_counter;
    update_attribute_value(HA_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_ANALOG_INPUT, ESP_ZB_ZCL_ATTR_ANALOG_INPUT_PRESENT_VALUE_ID, &n_count, "spray counter");
    break;
  case ESP_ZB_CORE_CMD_WRITE_ATTR_RESP_CB_ID:
    ESP_LOGW(TAG, "Receive Zigbee WRITE_ATTR_RESP_CB_ID");
    break;
  default:
    ESP_LOGW(TAG, "Receive Zigbee action(0x%x) callback", callback_id);
    break;
  }
  return ret;
}

static void esp_zb_task(void *pvParameters) {
  static char manufacturer[16], model[16], firmware_version[16], firmware_date[16];
  /* initialize Zigbee stack */
  esp_zb_cfg_t zb_nwk_cfg = ESP_ZB_ZED_CONFIG();

  esp_zb_sleep_enable(true);

  esp_zb_init(&zb_nwk_cfg);

  esp_zb_sleep_set_threshold(400);
  
  set_zcl_string(manufacturer, MANUFACTURER_NAME);
  set_zcl_string(model, MODEL_NAME);
  set_zcl_string(firmware_date, FW_BUILD_DATE);

  char fw_version[10];
  sprintf(fw_version, "%d", FIRMWARE_VERSION);
  set_zcl_string(firmware_version, fw_version);

  zcl_basic_manufacturer_info_t info = {
      .manufacturer_name = manufacturer,
      .model_identifier = model,
      .firmware_version = firmware_version,
      .firmware_date = firmware_date,
      .power_source = ESP_ZB_POWER_SOURCE_DC,
  };

  esp_zb_endpoint_config_t endpoint_config = {
      .endpoint = HA_ENDPOINT,
      .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
      .app_device_id = ESP_ZB_HA_ON_OFF_LIGHT_DEVICE_ID,
      .app_device_version = 0,
  };

  esp_zb_cluster_list_t *esp_zb_cluster_list = esp_zb_zcl_cluster_list_create();

  ESP_ERROR_CHECK(esp_zb_cluster_list_add_basic_cluster(esp_zb_cluster_list, esp_zb_create_basic_cluster(&info), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
  ESP_ERROR_CHECK(esp_zb_cluster_list_add_identify_cluster(esp_zb_cluster_list, esp_zb_create_identify_cluster(), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
  ESP_ERROR_CHECK(esp_zb_cluster_list_add_ota_cluster(esp_zb_cluster_list, esp_zb_create_ota_cluster(), ESP_ZB_ZCL_CLUSTER_CLIENT_ROLE));
  ESP_ERROR_CHECK(esp_zb_cluster_list_add_on_off_cluster(esp_zb_cluster_list, esp_zb_create_on_off_cluster(), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));

  // ESP_ERROR_CHECK(esp_zb_cluster_list_add_analog_value_cluster(esp_zb_cluster_list,e sp_zb_create_analog_value(3254), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
  
  /* this cluster is used to send the value of the number of sprays. */
  ESP_ERROR_CHECK(esp_zb_cluster_list_add_analog_input_cluster(esp_zb_cluster_list, esp_zb_create_analog_input(spray_counter), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
  
  /* This cluster is used to adjust the spray interval. */
  ESP_ERROR_CHECK(esp_zb_cluster_list_add_analog_output_cluster(esp_zb_cluster_list, esp_zb_create_analog_output(spray_interval), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
  
  // ESP_ERROR_CHECK(esp_zb_cluster_list_add_diagnostics_cluster(esp_zb_cluster_list, esp_zb_create_diagnostics_cluster(), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));


  /* Separate endpoint and cluster for sending battery voltage */
  esp_zb_cluster_list_t *esp_zb_cluster_list2 = esp_zb_zcl_cluster_list_create();
  ESP_ERROR_CHECK(esp_zb_cluster_list_add_analog_input_cluster(esp_zb_cluster_list2, esp_zb_create_analog_input(6565), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));

#ifdef USE_BATTERY_MOD
  ESP_ERROR_CHECK(esp_zb_cluster_list_add_power_config_cluster(esp_zb_cluster_list, esp_zb_create_power_cfg_cluster(), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
#endif

  ESP_ERROR_CHECK(esp_zb_zcl_add_privilege_command(HA_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, ESP_ZB_ZCL_CMD_ON_OFF_TOGGLE_ID));


  esp_zb_ep_list_t *esp_zb_ep_list = esp_zb_ep_list_create();                  // Create endpoint list
  esp_zb_ep_list_add_ep(esp_zb_ep_list, esp_zb_cluster_list, endpoint_config); // Added cluster list to ep_list

  /* EP 10    */
  endpoint_config.endpoint = HA_ENDPOINT + 10;
  esp_zb_ep_list_add_ep(esp_zb_ep_list, esp_zb_cluster_list2, endpoint_config);


  esp_zb_device_register(esp_zb_ep_list);
  esp_zb_core_action_handler_register(zb_action_handler);
  esp_zb_set_primary_network_channel_set(ESP_ZB_PRIMARY_CHANNEL_MASK);

  ESP_ERROR_CHECK(esp_zb_start(false));
  esp_zb_stack_main_loop();

}

bool ZbGetStatus(void) {
  return zb_connected;
}

void ZbSetup(void) {
  stay_awake(true);

  esp_zb_platform_config_t config = {
      .radio_config = ESP_ZB_DEFAULT_RADIO_CONFIG(),
      .host_config = ESP_ZB_DEFAULT_HOST_CONFIG(),
  };

  
  ESP_ERROR_CHECK(esp_zb_platform_config(&config));

  esp_zb_set_default_long_poll_interval(LONG_POLL_INTERVAL_MS);

  uint32_t interval_poll = esp_zb_get_default_long_poll_interval();

  ESP_LOGW(TAG, "Long_poll_interval: %d", (int)interval_poll);


  xTaskCreate(esp_zb_task, "Zigbee_main", 4096, NULL, 5, NULL);

}