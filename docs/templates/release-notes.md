# RobustBoot <VERSION> with Linux 7.4

Recovery and boot menu for the Xiaomi Redmi 4X and Redmi Note 5A Prime / Y1. One image for both; it recognises the phone.
**Back up what you need first.** The bootloader must be unlocked, and **unlocking it erases the phone**.

| Phone | How to use it |
|---|---|
| Redmi 4X (santoni) | try it with `fastboot boot`, then flash it to **recovery** |
| Redmi Note 5A Prime / Y1 (ugg) | <works (tester) / **not tried yet**: `fastboot boot` first, and please tell us> |

**New in <VERSION>**
- <what a user notices, one line each>

**The kernel**
- <only when it changed>

## Use it
1. Start the phone in fastboot (volume down + power) and connect it to a computer.
2. `fastboot boot <IMAGE>`: runs from memory, writes nothing by itself.
3. When all is well: `fastboot flash recovery <IMAGE>`
4. Is RobustBoot in your boot partition too? Home then offers **update**: tap it, so the boot menu is the new one.

If the screen stays black for a minute, hold power until the phone restarts.

## Known limits
- If RobustBoot ever says **DO NOT RESTART**, leave the phone on and ask us first
- Do not change partitions with commands in the terminal: the checks do not apply there
- <what is not tested; a fix nobody has tried on the phone it is for is called that>

## Tell us how it goes
Your phone, and what worked or did not. `adb shell dmesg > dmesg.txt` holds the serial number and Wi-Fi addresses: send it privately, never in a public post.

Plugin: [RobustBrowserLite <x.y.z>](https://github.com/srisurya97/RobustBrowserLite/releases/tag/v<x.y.z>), a light web browser
Source: tag `v<VERSION>-mainline-7.4` in github.com/srisurya97/RobustBoot and github.com/srisurya97/RobustBoot-linux
Credits: @VSS997, @adiyat580 (Note 5A testing), and the projects named in the README

sha256 <SHA256>
