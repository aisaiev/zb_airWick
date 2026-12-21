# Zigbee Air Freshener with ESP32-H2

> **Fork of [alex-omk/zb_airWick](https://github.com/alex-omk/zb_airWick).** Changes in this fork:
> - The device rejoins the network on its own if it loses its parent (coordinator or router), instead of staying asleep until the battery is reinserted.
> - Fast polling for 2 minutes after boot or join, so the Zigbee2MQTT interview and **Reconfigure** succeed on the sleepy device.
> - The battery is measured and reported right after joining, not only an hour later.
> - Measurements and wiring for the **Bumblebee-V04** board revision.

## Overview
This project aims to customize and integrate an **Air Wick air freshener** into a smart home system using the Zigbee protocol. The modification allows remote control and automation of the air freshener via **Zigbee2MQTT**.

## Requirements

### Hardware
- **Air Freshener** ([Official Website](https://www.airwick.co.uk/products/automatic-sprays/spring-delight))
- **ESP32-H2 Supermini** ([Buy on AliExpress](https://www.aliexpress.com/w/wholesale-esp32h2-supermini.html?spm=a2g0o.productlist.search.0))
- **Li-ion 14500 3.7V Battery**
- **Two 300kΩ Resistors**

<p align="center"> <img src="docs/images/air_wick.jpg" width="170"> <img src="docs/images/esp32-h2.jpg" width="150"> <img src="docs/images/bat.jpg" width="200"> </p>

### Tools
- **Drill & Drill Bits**
- **Wires**
- **Soldering Iron**

## Modifications
A detailed guide on disassembling the Air Wick device and making the necessary modifications can be found **[here](docs/airwick_mod.md)**.

If your board is marked **Bumblebee-V04**, see the **[Bumblebee-V04 measurements](docs/bumblebee_v04_measurements.md)** for the motor wiring.

## Notes  

- Since the device operates in **sleep mode**, there may be a delay of **up to 10 seconds** before executing the spray command after it is sent.  
- By default, the spray interval is set to **120 minutes**. You can change this value in the **Exposes** tab in **zigbee2mqtt**. Setting the value to **0** disables automatic spraying.  
- The battery status report is sent **right after joining the network**, then **once per hour**.  
- If the device loses its network (for example, the coordinator is unplugged), it checks again and restarts itself with a growing pause: **1, 2, 4 … up to 30 minutes**. It can therefore take up to 30 minutes to reappear after a long outage; no need to reinsert the battery.  
- The **Reset** command in the **Exposes** tab is used to reset the spray counter.  
- Holding the **BOOT** button for approximately **1.5 seconds** will reset the device and put it into pairing mode.  
- After a reset or re-pairing, press **Reconfigure** in Zigbee2MQTT within **2 minutes** of the device starting (reinsert the battery to start it again if needed). Without this, the spray counter and battery reports are not sent.  

## Build

This project can be built with the [ESP-IDF build system](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/build-system.html)

To compile the firmware, **ESP-IDF v5.3.2** is required. Make sure you have the correct version installed before building the project.

Configure:

    idf.py set-target esp32h2

Build:

    idf.py build

Flash:

    idf.py flash

## OTA
The project supports Over-the-Air (OTA) updates.
For setup instructions, please refer to the official [Zigbee2MQTT](https://www.zigbee2mqtt.io/guide/usage/ota_updates.html#local-ota-index-and-firmware-files) documentation.

>   ⚠️ **Note:** The OTA update process is very slow — it usually takes **around 40–50 minutes** to complete.
>   It is **not recommended** to start the update if the battery charge is below 60%.

my_index.json
```bash
[
    ....
  {
    "url": "ota_img/zb-airWick.ota",
    "force": true,
    "imageType": 4113,
    "manufactureCode": 2810
  },
    ....
]
```

## Zigbee2MQTT

This project is supported via an **external converter**.

### Zigbee2MQTT 2.x

Copy the converter into the `external_converters` folder next to `configuration.yaml`:

```bash
mkdir -p zigbee2mqtt_dir/data/external_converters
cp proj_dir/z2m/air_wick.js zigbee2mqtt_dir/data/external_converters/
```

Zigbee2MQTT **2.11 and later** loads external converters only when this is enabled in `configuration.yaml` (2.0–2.10 load them without it):

```yaml
advanced:
  enable_external_js: true
```

Restart **Zigbee2MQTT** to apply changes. The old `external_converters:` option in `configuration.yaml` is no longer used in 2.x.

### Zigbee2MQTT 1.x

```bash
cp proj_dir/z2m/air_wick.js zigbee2mqtt_dir/data
```

Add the following to `configuration.yaml` and restart **Zigbee2MQTT**:

```yaml
external_converters:
  - air_wick.js
```

## Exposes
<p align="left"> <img src="docs/images/z2m_exposes.png" width="900"></p>

## Bind
Once the device is paired successfully, make sure to check the **Bind** tab. The settings should appear as shown in the screenshot.  
<p align="left"> <img src="docs/images/z2m_bind.png" width="900"></p>

## Reporting

Additionally, check the **Reports** tab and ensure that all reports are disabled.
<p align="left"> <img src="docs/images/z2m_reporting.png" width="900"></p>

## License
This project is open-source and distributed under the **MIT License**.


