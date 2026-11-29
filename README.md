# digicharm (kitty)

a 3d printed bag charm with a round 1.43" touch screen, 3 tamagotchi-style buttons and a rechargeable battery.
clock, iphone notifications, sudoku and photos.

full build guide: https://www.instructables.com/DigiCharm/

## files

| folder | what |
| --- | --- |
| `print/` | kitty shell, lid, button cap (print 3), bow |
| `pcb_gerbers/` | button pcb. upload `digicharm_button_pcb_gerbers.zip` to jlcpcb or pcbway, 1.6 mm |
| `firmware/digicharm/` | main firmware (arduino) |
| `firmware/digicharm_test/` | hardware test sketch |
| `digicharm_wiring_table.png` | wiring |

## arduino

- esp32 board package 3.3.8
- libraries: LovyanGFX 1.2.33, NimBLE-Arduino 2.5.2
- board: esp32s3 dev module, 16mb flash, opi psram, usb cdc on boot enabled
- partition: 16m flash (3mb app/9.9mb fatfs)
