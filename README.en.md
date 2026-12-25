🇫🇷 [Français](README.md) · 🇬🇧 **English**

# Desk companion: a micro-LLM and its agent on an ESP32-P4

A small language model (1.25 million parameters), trained from scratch, running **entirely on an ESP32-P4 board**, with no cloud. It answers in French from real measurements (air sensor, barometer, weather, forecast) and calls the tools it needs by itself.

The project covers the whole chain: tokenizer, transformer, training, int8 quantization, C++ inference engine, tool-calling agent, touch interface.

> The model speaks French, and the source code is commented in French.

<p align="center"><img src="images/carte.jpg" width="380" alt="The board running, with the BME680 sensor"></p>

The companion in one minute (the web page is the one served by the board; the board's screens are redrawn from the code):

<div align="center">

https://github.com/user-attachments/assets/dbb0bcad-27e9-4c2b-a5ce-ec17072c014d

</div>

## In numbers

| | |
|---|---|
| Model size | 1.25 million parameters, 1.4 MB in int8 |
| Right tool chosen | 100% on 3,900 requests absent from the training corpus (same intents, other values) |
| Correct sentences | 100% on the same requests |
| Response time on the board | 0.6 to 0.75 s per request, tool call included |
| Boot | screen usable 3 s after power-on |
| Board vs PC | same tools and same arguments on the 35 check requests; 33 identical sentences, 2 equally valid variants |
| Tests | 465 automated tests on the C# side |

A "correct sentence" is one the dataset could have produced for those values: the evaluation bench checks every answer, it does not just measure similarity.

## What the model is for

The model is the companion's "voice", and it decides what to look up. For each request it does two things:

1. **Choose the tool**: starting from an intent (`<intent=sortie>`, "going out"), it writes the call to the tool it needs (`<call>get_weather()`), or to two tools in a row when required (weather, then the sensor, to decide whether to air the room).
2. **Write the answer**: once the tool result is in, it writes a French sentence that fits the values, never quite the same from one time to the next.

Everything else is ordinary code: reading the sensor, querying the weather, counting down the Pomodoro, drawing the screen. The code also keeps the model in check: a grammar prevents it from writing a malformed tool call, numbers are inserted by the code in place of markers (`<TEMP>` becomes "22 degrés"), and a doubtful sentence is replaced by a fallback sentence.

It is not a general-purpose assistant: it only knows the twelve intents it was trained on, and you do not talk to it in free text. That narrow scope is what lets such a small model be reliable.

## What the board does

| Tile | What happens |
|---|---|
| Air | The model calls `read_environment` (BME680 sensor) and describes the air in the room, or advises airing it |
| Weather | The model calls `get_weather` and reports the weather, or gives advice before going out; an animated scene replaces the face (sun, clouds, rain, snow, storm, fog, by day or by night, with the moon in its current phase) |
| Forecast | The code draws 24 hours and 3 days; one line gives the pressure measured by the sensor and its trend over three hours; the model comments on the forecast or on the barometer (`get_forecast`, `get_rain`, `get_pressure`) |
| Pomodoro | The model starts or stops a [Pomodoro](https://en.wikipedia.org/wiki/Pomodoro_Technique) (`start_pomodoro`, `stop_pomodoro`); the tile shows the time left |
| Charts | Temperature, humidity, gas and pressure over the last 24 hours |
| Settings | A list that scrolls under the finger: volume, brightness, idle-clock delay, quotes, automatic screen standby, wake on motion, good morning and good evening, screen flipped by 180 degrees (for a board standing upside down), address of the web page and its QR code |

On top of that: an idle clock (digital or analog, with the date, the room's temperature and humidity, and a quote), a screen that dims and then turns off when unused (a touch wakes it, or a movement if the motion detector is connected), short sounds, and Wi-Fi setup by showing the camera the sharing QR code from a phone.

The **face** is a little alive: at rest it blinks and sometimes glances sideways; touched, it smiles, then laughs if you do it again, and sulks for a few seconds if you insist; before the idle clock its eyelids droop and it falls asleep, small "z" letters above it, until a touch startles it awake. It also has **moods**: a drop of sweat at its temple when the room goes above 27 °C, shivers below 17 °C, an uneasy look when the air is stale, yawns after 10 pm. And it dresses up: a woolly hat in December, confetti on January 1st, sunglasses on a hot sunny day. All of this can be switched off from the web page.

The model's sentence **is written before your eyes**, a few letters at a time, while it is being generated: you watch it work, and start reading before it is done.

At the end of a **Pomodoro**, the face laughs under falling confetti, and the board counts the day's sessions (the count survives a restart and resets at midnight).

Three **reminders at fixed times** are set from the web page (a time, days, a short text): when the time comes, the board plays a sound and shows the reminder until someone touches "Vu" (seen).

The web page is split into five views, chosen from a menu. The last one, "La carte" (the board), can **restart** the board, **shut it down** (it only starts again once unplugged and plugged back in) and make it **create its own Wi-Fi network** alongside the home one: the page then shows that network's QR code and password.

A **night range** (11 pm to 7 am by default, adjustable from the web page) keeps the board quiet: no unprompted alert or greeting, no sound when a note arrives, screen off after one quiet minute (the motion sensor still works as it does by day). The alarm clock still rings, and anything you ask by touching the screen works as it does by day.

The board also serves a **web page** to any browser on the same Wi-Fi network: current readings, charts of the last 24 hours, a note to leave on the screen, the readings log to download as CSV, the alarm, the settings and the board's memory usage. It updates by itself: the board pushes what changes over a permanent channel (websocket), within about a second. It answers at its IP address and at a name unique to each board (`http://compagnon-xxxx.local/`), which can be changed from the page ("bureau" gives `http://bureau.local/`); the last line of Settings shows a QR code to scan with a phone. The page has no password: any device on the network can read the measurements, change the settings and send a message.

The board can also be connected to **Kiwibi**, a service to monitor and control your devices remotely (measurements, messages, drawings, settings), through the [kiwibi-esp-idf](https://github.com/Stan92/kiwibi-esp-idf) component. It is **optional**: without the connection code entered in the web page, the board does not contact this service and everything else works. If the board cannot reach Kiwibi, its page says why under « Code enregistré, liaison en cours… » (network not found, Wi-Fi password refused, key refused…), and Kiwibi learns it at the next connection. The Kiwibi server is not public yet.

You can **leave a note** on the board from that page (120 characters at most): two notes announce it, the screen wakes up and shows it in a speech bubble until someone touches "Vu" (seen). A program can do the same, to announce the end of a long job, with a green, red or blue badge depending on `etat` (`ok`, `echec`, `info`):

```
curl http://compagnon-xxxx.local/api/message -d "texte=Build finished" -d "detail=465 tests passed" -d "etat=ok"
```

Messages are read one at a time, oldest first, and survive a reboot. The board keeps five at most: beyond that it refuses, and the page says so (the server answers 409). An announcement replaces the previous one if it has not been read; a hand-written note is never replaced. The screen only shows the characters of its font (Latin alphabet, accents, punctuation): emoji are removed.

You can also **draw**: the "Dessiner" (draw) tab offers a canvas, six colours, undo, clear and an optional caption. The page does not send an image but the strokes, in the order they were drawn (a few hundred bytes): the board replays the drawing stroke by stroke, in two to three seconds. A drawing is queued with the notes: same queue of five messages, same "Vu" button.

An **alarm** is set by touching the time in the status bar, or from the web page: a time, the days of the week, a switch. When it rings, the screen wakes up with two buttons, "Arrêter" (stop) and "Reporter de 10 minutes" (snooze); left unanswered, it goes quiet after five minutes. The board has no battery-backed clock: without Wi-Fi it does not know the time, and the alarm does not ring.

The board also speaks **without being touched**. It then asks itself the request, and the model still writes the sentence, announced by two notes:

- the air in the room gets worse (stale, too dry, too humid, too hot or too cold, confirmed over several readings);
- the pressure drops fast (3.6 hPa in three hours): the weather is about to turn;
- a window was left open: the board guesses it from the room temperature dropping, and says so after a quarter of an hour, then half an hour.

A typical request: the tile sends `<intent=sortie>`, the model writes `<call>get_weather()`, the code runs the tool and appends `<result>meteo=pluie;temp_ext=9>`, then the model writes the sentence: "Il pleut et il fait 9 degrés : prends un parapluie !" (it is raining and 9 degrees: take an umbrella). About 0.6 second on the board.

That exchange can be watched for real: the **"Sous le capot"** (under the hood) page (`http://compagnon-xxxx.local/capot`, or the "Regarder" button of the web page) shows the model's latest answer token by token. It shows what the code wrote and what the model wrote, the model's three preferred tokens at each step with their probability, the time each one took, the places where the tool-call grammar left a single choice, and how the markers (`<TEMP_EXT>`) become the displayed sentence. Eight buttons ask the model a request; the board answers on its screen, and the page receives the details. Answers the board gives on its own (a tile touched, an alert) show up there too.

## Screens

Screenshots taken on the board itself (320 × 480 pixels), with real measurements and the model's own sentences; the "Web page" images show the pages served by the board, seen in a browser:

<table>
<tr>
<td align="center"><img src="images/air.png" width="200" alt="Air: the model describes the room"><br>Air: the model describes the room</td>
<td align="center"><img src="images/meteo.png" width="200" alt="Weather"><br>Weather</td>
<td align="center"><img src="images/pomodoro.png" width="200" alt="Pomodoro running"><br>Pomodoro running</td>
<td align="center"><img src="images/previsions.png" width="200" alt="Forecast, with the model's comment"><br>Forecast, with the model's comment</td>
</tr>
<tr>
<td align="center"><img src="images/courbes.png" width="200" alt="Sensor charts"><br>Sensor charts</td>
<td align="center"><img src="images/reglages.png" width="200" alt="Settings"><br>Settings</td>
<td align="center"><img src="images/horloge.png" width="200" alt="Idle clock"><br>Idle clock</td>
<td align="center"><img src="images/horloge-analogique.png" width="200" alt="Analog clock"><br>Analog clock</td>
</tr>
<tr>
<td align="center"><img src="images/reveil.png" width="200" alt="Setting the alarm"><br>Setting the alarm</td>
<td align="center"><img src="images/sonnerie.png" width="200" alt="The alarm rings"><br>The alarm rings</td>
<td align="center"><img src="images/message.png" width="200" alt="A note left from the web page"><br>A note left from the web page</td>
<td align="center"><img src="images/annonce.png" width="200" alt="An announcement sent by a program"><br>An announcement sent by a program</td>
</tr>
<tr>
<td align="center"><img src="images/visage-bonnet.png" width="200" alt="In December, the face wears a winter hat"><br>In December, the face wears a winter hat</td>
<td align="center"><img src="images/visage-rire.png" width="200" alt="Three taps on the face: it laughs"><br>Three taps on the face: it laughs</td>
<td align="center"><img src="images/visage-lunettes.png" width="200" alt="Bright sun outside: sunglasses"><br>Bright sun outside: sunglasses</td>
<td align="center"><img src="images/visage-confettis.png" width="200" alt="End of a Pomodoro: confetti"><br>End of a Pomodoro: confetti</td>
</tr>
<tr>
<td align="center"><img src="images/page-web.png" width="200" alt="Web page: readings and charts"><br>Web page: readings and charts</td>
<td align="center"><img src="images/page-web-menu.png" width="200" alt="Web page: the menu"><br>Web page: the menu</td>
<td align="center"><img src="images/page-web-dessin.png" width="200" alt="Web page: a drawing to send"><br>Web page: a drawing to send</td>
<td align="center"><img src="images/dessin.png" width="200" alt="The drawing, replayed stroke by stroke on the board"><br>The drawing, replayed stroke by stroke on the board</td>
</tr>
<tr>
<td align="center"><img src="images/page-web-rappels.png" width="200" alt="Web page: alarm and reminders"><br>Web page: alarm and reminders</td>
<td align="center"><img src="images/page-web-reglages.png" width="200" alt="Web page: settings"><br>Web page: settings</td>
<td align="center"><img src="images/page-web-carte.png" width="200" alt="Web page: the board (memory, network, restart)"><br>Web page: the board (memory, network, restart)</td>
<td align="center"><img src="images/page-web-capot.png" width="200" alt="Web page: under the hood, the model token by token"><br>Web page: under the hood, the model token by token</td>
</tr>
</table>

These images are produced by the firmware: with `kEssaiCaptures = true` in `main.cpp`, the board cycles through its screens and sends them over the serial port, and `tools/captures_ecran.py` turns them into PNG files. `kEssaiVisages` does the same for the face's expressions and decorations, with a phrase naming each one.

## Hardware

- **Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5** board ([Amazon](https://www.amazon.fr/dp/B0HQ48VD8B)): dual-core ESP32-P4, 32 MB of PSRAM, 16 MB of flash, 320 × 480 touch screen, camera, speaker, Wi-Fi through an ESP32-C6.
- **BME680** sensor on I2C, address 0x76 ([Amazon](https://www.amazon.fr/dp/B0DPQDJVF1)).

<p align="center"><img src="images/carte-waveshare.jpg" width="640" alt="The Waveshare board: dimensions, connectors and buttons"><br>The board: dimensions, connectors and buttons (manufacturer's illustration, Waveshare)</p>

The sensor plugs into the board's I2C bus (the touch controller's bus, GPIO 7 and 8) with four wires:

| Sensor pin | Board pin |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SCL | SCL |
| SDA | SDA |

- **AM312** infrared motion detector, optional ([Amazon](https://www.amazon.fr/dp/B0CPY6N7WM)).

With it, the sleeping screen wakes when you come close, and stays on as long as someone moves in front of the board. The board also says good morning at the first arrival of the morning (5 am to 11 am), with the current weather and a piece of advice before going out, and good evening at the first arrival of the evening (6 pm to 11 pm), with tomorrow's weather; an arrival is a movement after twenty quiet minutes, and the greeting can be turned off from the web page. It has three pins, whose order differs from one manufacturer to another: rely on the markings of the module or on the seller's page.

| Detector pin | Board pin |
|---|---|
| VCC | 3V3 |
| GND | GND |
| OUT | 2 (GPIO2) |

The board header has a single 3V3 pin, already used by the BME680: both share it, for instance through a breadboard. Do not power the detector from the neighbouring 5V pin without checking that its output stays at 3.3 V. Without a detector there is nothing to configure: the board simply never sees any motion.

The module's other pins stay unconnected. Without the sensor the board still works: the Air tile says so.

The model never leaves the board. Only the weather and the quotes go through the Internet: the board asks an IP geolocation service for its approximate position (ipwho.is, falling back to geojs.io), then asks Open-Meteo for the forecast. Once a day it also asks Bonjourr's public API for about twenty quotes (in French), keeps those that fit under the clock and shows a random one each time the clock appears; without Wi-Fi it carries on with the last ones received.

## Repository layout

| Folder | Contents |
|---|---|
| `llm/pc` | .NET 10 solution `LlmLab.slnx`: the transformer and the tokenizer written in C# (the reference), the dataset generator, the agent, the evaluation bench, the tests. Training scripts in `training/`. See `llm/pc/README.md` (in French). |
| `llm/firmware/companion` | The ESP-IDF firmware in C++: inference engine (`components/llm`), agent (`components/agents`), tools, sensors, Wi-Fi, camera, sound, interface (`components/ui`). |

The C# code is the reference: each building block of the engine is written and tested there first, then translated to C++. A check then compares the board with the PC, answer by answer.

## The model

The model files and the datasets are not in the repository. To rebuild them, from `llm/pc`:

```
dotnet run --project LlmLab.DatasetGenerator -- -n 144000 -s 42 -f agent -o training/data/companion-v7-agent
```

then, on a machine with PyTorch and [llama2.c](https://github.com/karpathy/llama2.c) (each script in `training/` documents its usage in its header):

```
COMPANION_NAME=companion-v7-agent bash prepare_companion.sh 512
COMPANION_MASK=1 COMPANION_DATA_DIR=~/llm/data/companion-v7-agent FOREGROUND=1 bash train_companion.sh companion-v7-agent-mask 512 128 6 8 8 11000 64 128 32
PYTHONPATH=. python export_q8.py companion-v7-agent-mask
```

The architecture is that of llama2.c (dimension 128, 6 layers, 8 heads, 512-token vocabulary), quantized to int8: 1.4 MB.

The model was trained on a **MacBook Pro M4 Max**, using the Apple chip's GPU (PyTorch, `mps` device). The scripts also work with an NVIDIA card.

## How it fits on a microcontroller

A full request costs about fifty passes through the model (reading the request, writing the tool call, reading the result, writing the sentence). The engine does about 70 per second. While it was being tuned, the time for a simple answer went from 1,690 ms down to 310 ms, with strictly identical answers at every step:

- **Weights in PSRAM** instead of read from flash: five times faster.
- **int8 quantization**: the model shrinks from 5 MB to 1.4 MB and the maths runs on integers.
- **ESP32-P4 vector instructions** (PIE) for the matrix-vector product, written in assembly and checked bit for bit against the reference version.
- **Second core**: a worker task shares each matrix product.
- **Compute only what is needed**: no output probabilities while the model is reading its input, position angles computed once, the start of the input reused from the cache when it has not changed.

The remaining bottleneck is PSRAM throughput.

## Getting started

1. Wire the sensor (see "Hardware").
2. Install ESP-IDF 6.1. The external components (board support, LVGL, camera, Wi-Fi) are downloaded automatically on the first build.
3. Build the model (section "The model"): you get `tok512.bin` and the int8 model.
4. Build and flash (next section).
5. On first boot, tap "Wi-Fi" at the top of the screen and show the camera the Wi-Fi sharing QR code from a phone. The network is remembered; time and weather then arrive on their own.

   Another way, without the camera: as long as it has no Wi-Fi, the board creates its own network. Open "Réglages" (settings), then "Page web", and scan the QR code shown: the phone joins that network and opens a page where you pick your home Wi-Fi and type its password. The board connects to it and closes its own network.

   **With no Wi-Fi at all** (on the move, for a demo): the same page offers "Utiliser la carte sans Wi-Fi" (use the board without Wi-Fi). The full web page then opens over the board's own network, at `http://192.168.4.1/`: readings, charts, notes and drawings, alarm, settings, "Sous le capot". The phone gives the board the time when it opens the page. Only what comes from the Internet is missing (weather, forecast, quotes): on the screen, the Weather and Forecast tiles are greyed out.

### Showing the Wi-Fi QR code on a phone

The phone must be connected to the network you want to share (2.4 GHz).

- **iPhone** (iOS 18 or later): **Passwords** app → **Wi-Fi** → pick the network → **Show Network QR Code**.
- **Android** (10 or later): **Settings** → **Network & internet** → **Wi-Fi** → tap the connected network → **Share**. On a Samsung: **Settings** → **Connections** → **Wi-Fi** → the network's gear icon → **QR code**.

Menu names vary slightly by brand and version. Hold the code squarely in front of the camera.

## Building and flashing the firmware

With ESP-IDF 6.1, from `llm/firmware/companion`:

```
idf.py build
python -m esptool --chip esp32p4 -p <PORT> -b 460800 write-flash --flash-mode dio --flash-size 16MB --flash-freq 80m 0x10000 build/companion.bin 0x410000 <tok512.bin> 0x420000 <model-q8.bin>
```

**Program version**: `PROJECT_VER` in the project's `CMakeLists.txt` (`1.2.0`). It is shown at startup (`App version`) and, if the board is connected to Kiwibi, on its page along with the kiwibi component's version. Raise it with each release: the last number for a fix, the middle one for a new feature.

The tokenizer and the model each have their own partition (`partitions.csv`): they only need reflashing when they change. When `partitions.csv` changes (a partition was added), the partition table must be reflashed too: `0x8000 build/partition_table/partition-table.bin`.

## Known ESP32-P4 issue and workaround

With ESP-IDF 6.1, the ESP32-P4 can crash intermittently with a "Load access fault" or "Store access fault" at a memory address that is actually valid. The issue is described in [esp-idf#19369](https://github.com/espressif/esp-idf/issues/19369): the preload setting the system applies to the level-1 data cache can stall that cache. How often it crashes depends on how the code is laid out in memory, which makes it misleading: an unrelated change can make the crashes appear or disappear.

The firmware ships a workaround, `main/cache_workaround.c`: a function that runs before `app_main` puts that cache back on a safe setting. Measured on this board: no crash in 72 boots with the workaround, against 2 in 8 for the same firmware without it. The cost is about 11% of inference speed.

The file should be removed once ESP-IDF is fixed: check the issue at each version upgrade.

## Tests

```
cd llm/pc
dotnet test LlmLab.slnx
```

The transformer tests compare the C# results with those of `run.c` (llama2.c); they need `stories260K.bin` and `tok512.bin` in `llm/pc/models` (see `llm/pc/README.md`).

## Limitations

- The motion detector only sees what moves: someone sitting still in front of the board lets the screen go to sleep. On our setup it reacts at about fifty centimetres. It only wakes the screen: the processor and Wi-Fi keep running.
- Without the BME680 sensor the board still works: the Air and Charts tiles are greyed out, the web page says so, and there is no barometer and no air alert. The sensor is only looked for at startup.
- The model only speaks French, and only about the twelve topics it was trained on.
- Outside the value ranges seen in training (5 to 40 degrees indoors, -20 to 45 outdoors, 10 to 95% humidity) it would answer wrongly without warning, so the code clamps every value before handing it over.
- The air-quality thresholds are starting values, not yet validated over time; a new BME680 needs several days of burn-in.
- Sensor readings are kept in flash (one every 5 minutes, about 65 days): the charts survive a reboot, and the board's web page (or `tools/historique.py`, over the cable) exports everything as CSV. Without Wi-Fi, readings carry no date.
- Wi-Fi is 2.4 GHz only. Without Wi-Fi the board has no weather; it then creates its own network (named after the board, with a random password shown on screen), through which a phone opens its web page and gives it the time.
- If the home Wi-Fi disappears along the way, the board retries forever and only creates its own network at the next restart.
- The workaround for the ESP32-P4 issue (see above) costs about 11% of speed.

## Roadmap

- Tune the air-quality thresholds over several days of measurements.
- Detect presence with the camera, to suggest a break after a long time at the desk.
- Explore the ESP32-C6's Bluetooth.
- Later, voice.

## License

The code in this repository is under the MIT license (`LICENSE` file). The Inter fonts embedded in the firmware keep their own license, the SIL Open Font License 1.1.

## Credits

- [llama2.c](https://github.com/karpathy/llama2.c) by Andrej Karpathy: the architecture, the file format and the reference code.
- [Inter](https://rsms.me/inter/) typeface by Rasmus Andersson (SIL Open Font License 1.1).
- Weather data: [Open-Meteo](https://open-meteo.com/).
- Quotes: [Bonjourr](https://bonjourr.fr/) public API.

## 🍹 Buy me a Caipi

This project is free and open, but Caipirinhas are not!

If you like my work or find this project useful, feel free to buy me a Caipi to support its development.

[![Buy me a Caipi](https://img.shields.io/badge/🍹_Buy_me_a_Caipi-A3E635?style=for-the-badge)](https://ko-fi.com/stan92200)

Thank you for your support, and cheers! 💚
