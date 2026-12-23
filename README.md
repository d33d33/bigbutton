# Big Christmas Button

Press a big button and every Christmas light turns on (with a jingle). Press again, they turn off.

- **Brain:** Arduino Nesso N1 (ESP32-C6). It runs its own Zigbee network as a coordinator, so you don't need a hub, bridge or Wi-Fi.
- **Switches:** one or more Innr SP 240 / OSP 240 Zigbee plugs, with the light strings plugged in.
- **Input:** a big push button.
- **Feedback:** a 12-LED NeoPixel ring around or under the button, plus the Nesso's screen and buzzer.

## Required material

| Qty | Part | Notes |
|-----|------|-------|
| 1 | **[Arduino Nesso N1](https://docs.arduino.cc/hardware/nesso-n1/)** (SKU TPX00227) | ESP32-C6 with Zigbee, screen, buzzer and battery built in |
| 1 or more | **[Innr Zigbee smart plug](https://www.amazon.fr/dp/B0FL83D4DS)** (SP 240 / OSP 240) | one per light string, or per power strip of light strings |
| 1 | **[Big arcade push button](https://www.amazon.fr/dp/B071FSKY6Q)** | only its normally-open contact is used; power any built-in lamp separately |
| 1 | **[Adafruit NeoPixel ring, 12 LEDs](https://www.amazon.fr/dp/B00KAE3R1U)** | the sketch defaults to an RGBW ring; for an RGB ring, change `RING_TYPE` (see [Wiring](#wiring)) |
| 1 | **Grove cable** with bare ends, or Grove-to-Dupont | connects the button and the ring to the Nesso |
| – | Hook-up wire, plus solder, Wago connectors or screw terminals | GND goes to both the ring and the button, so it has to be split |
| 1 | **USB-C cable and 5 V USB power supply** | keeps the Nesso powered; its battery covers short unplugs |
| optional | 330 Ω resistor | in series with the ring's data line, if the ring flickers |
| optional | Enclosure / box for the button | see the example igloo shell in [3D-printed shell](#3d-printed-shell-example) |

**Tools:**
- a computer with the Arduino IDE 2.x (or `arduino-cli`);
- wire strippers;
- a soldering iron, if your button and ring have solder pads rather than screw terminals.

**Software:**
- the **esp32 by Espressif Systems** board package (tested with 4.0.0);
- the **Arduino_Nesso_N1** library;
- the **Adafruit NeoPixel** library.

[Build & upload](#build--upload) has the install steps.

## Files

| File | What it is |
|------|------------|
| `bigbutton.ino` | the sketch |
| `sketch.yaml` | the board and options for `arduino-cli`, so no extra flags are needed |
| `README.md` | this guide |
| `3d/igloo.f3d` | example igloo shell, Fusion 360 source |
| `3d/igloo.stl` | the same igloo, ready to slice |
| `3d/igloo.png` | a render of the igloo |

## Wiring

The button and the ring share the Nesso N1's **Grove** port. A Grove cable with bare ends works well.

| Nesso N1 Grove      | Goes to                                  |
|---------------------|------------------------------------------|
| GPIO4 (IO1)         | button contact 1                         |
| GPIO5 (IO0)         | ring **DIN** (data in)                   |
| power (VCC)         | ring **5V** / VCC                        |
| GND                 | ring **GND** and button contact 2        |

- The button needs no resistor, because the internal pull-up is used. If your button has a built-in lamp, power the lamp separately. Many of those lamps need 12 V.
- The Grove power pin is switched on by the sketch at startup, so the ring stays dark until the sketch runs.
- The ring's brightness is capped at 60/255 (`RING_BRIGHTNESS` in the sketch) to keep the current low on battery.
- The sketch is set up for an **RGBW** ring (`RING_TYPE = NEO_GRBW`). With an RGB-only ring, the last LEDs get no data or show garbage. In that case, change `RING_TYPE` to `NEO_GRB + NEO_KHZ800`. The reverse also happens: an RGBW ring driven as RGB leaves the last 3 LEDs dark.
- If the ring flickers or shows wrong colours, add a ~330 Ω resistor in series with DIN. The ESP32 sends 3.3 V data into a 5 V ring, which some rings dislike. Keeping the data wire short also helps.

## Build & upload

### Arduino IDE

1. In **Preferences → Additional boards manager URLs**, add
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
2. In **Boards Manager**, install **esp32 by Espressif Systems** (tested with 4.0.0).
3. Choose **Tools → Board → esp32 → Arduino Nesso N1**.
4. Set **Tools → Zigbee mode → Zigbee ZCZR (coordinator/router)**.
5. Set **Tools → Partition Scheme → Zigbee ZCZR 4MB with spiffs**.
6. In **Library Manager**, install these libraries:
   - **Arduino_Nesso_N1**, and accept its dependencies (M5GFX, Arduino_BMI270_BMM150). It drives the screen.
   - **Adafruit NeoPixel**. It drives the ring.
7. Upload `bigbutton.ino`.

> **`'{build.mcu}' is not one of ...` error?** When you plug in the Nesso N1, the IDE auto-selects a hidden placeholder board called **ESP32 Family Device**. That placeholder doesn't know which chip it is. Pick **Arduino Nesso N1** by hand in **Tools → Board → esp32** and keep the same port. You only need to do this once per sketch.

### arduino-cli

`sketch.yaml` already contains the full FQBN.

```bash
arduino-cli compile --upload -p /dev/cu.usbmodem* .
```

## Pairing the plugs (one time)

The pairings are stored in the Nesso N1's flash, so they survive reboots and power cuts.

1. Power the Nesso N1. After every boot, the network stays open for pairing for **3 minutes**. You can reopen it at any time by holding the button for **5 s** until you hear **2 beeps**, then releasing it.
2. Plug in the Innr plug and **factory-reset it** so it looks for a new network. On the SP/OSP 240, hold the plug's button for about 6 s until the LED blinks. The exact timing is in the Innr manual.
3. When the plug joins, you hear a rising double beep and the serial monitor (115200 baud) lists the plug.
4. Repeat for every plug while the network is still open.

## Button actions

| Action                                  | Effect                                           |
|-----------------------------------------|--------------------------------------------------|
| short press                             | all plugs ON + jingle / all plugs OFF            |
| hold 5 s (2 beeps), then release        | open the network for 3 min to pair more plugs    |
| hold 15 s (long low beep), then release | forget all plugs (Zigbee factory reset), reboot  |

A low buzz on a short press means no plug is paired yet.

The Nesso N1's own **KEY1** button works exactly like the big button, which is handy for testing before wiring.

## Ring

| State                     | Ring                                                         |
|---------------------------|--------------------------------------------------------------|
| lights off                | slow red breathing ("press me")                              |
| switching on              | gold wipe around the ring                                    |
| lights on                 | red / green / gold garland with random sparkles              |
| pairing open              | yellow comet spinning                                        |
| holding the button        | fills up in yellow to 5 s (pair), then in red to 15 s (forget) |
| new plug paired           | green blink                                                  |
| press with no plug paired | red blink                                                    |

The ring runs in its own task, so it keeps animating while the jingle plays.

## Screen

- **Top:** a garland of bulbs that twinkle when the lights are on and stay dark when they're off.
- **Middle:** a big **ON** (green) or **OFF** (grey).
- **Bottom:** the status line:
  - the number of paired plugs;
  - **No plug - hold 5 s** when nothing is paired;
  - **Pairing m:ss** while the network is open;
  - while you hold the button, what releasing it will do (**pair plugs** or **FORGET ALL**).
- **Bottom right:** the battery level as a percentage and an icon. It is green above 50 %, orange above 20 % and red below that. A yellow bolt means the battery is charging over USB. It shows `--%` until the fuel gauge gives a valid reading. The level is read every 5 s.

## 3D-printed shell (example)

![Igloo shell](3d/igloo.png)

An example igloo-shaped shell, with a block pattern, an entrance tunnel and an opening at the top.

| File | Use |
|------|-----|
| [`3d/igloo.f3d`](3d/igloo.f3d) | Fusion 360 source, to edit the shape or resize the openings for your button |
| [`3d/igloo.stl`](3d/igloo.stl) | mesh to slice and print |

The STL measures about **330 × 251 × 122 mm**, assuming millimetres: the dome is about 212 mm across and the tunnel sticks out to one side. That is larger than many print beds. You may need to scale it down, split it, or print it on a large-format printer. Check the top opening against your button's size before printing.

## Notes

- The button sends explicit **On** or **Off** commands, not *toggle*, so all the plugs stay in sync.
- The Nesso N1 polls the plugs' state every 10 s. If someone switches a plug by hand, the next press still does the expected thing.
- Range: the Innr plugs are Zigbee routers, so each plug extends the network for the plugs farther away.
