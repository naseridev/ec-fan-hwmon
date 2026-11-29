# ec-fan-hwmon

A generic, read-only Linux `hwmon` kernel module that reads laptop fan RPM directly from ACPI Embedded Controller (EC) registers.

Useful for laptops whose WMI/ACPI interface reports `0 RPM` or omits the GPU fan.

## Supported Laptops (Out-of-the-Box via DMI)
- **ASUS TUF Gaming F15 (FX506LH)** — CPU (`0x66`), GPU (`0x68`), 16-bit LE, `2156220 / raw`

*Have another laptop? Open a PR to add your DMI entry to `ec_fan_dmi_table`!*

## Installation (DKMS)
~~~bash
sudo cp -r . /usr/src/ec-fan-hwmon-1.0.0
sudo dkms add -m ec-fan-hwmon -v 1.0.0
sudo dkms build -m ec-fan-hwmon -v 1.0.0
sudo dkms install -m ec-fan-hwmon -v 1.0.0
sudo modprobe ec_fan_hwmon
~~~

## Using on Any Other Laptop (Custom Parameters)
No recompilation needed. Pass your EC register addresses and formula when loading the module:

~~~bash
# Example 1: Period-based 16-bit Little-Endian (e.g. ASUS TUF)
sudo modprobe ec_fan_hwmon fan1_reg=0x66 fan2_reg=0x68 reg_width=16 mode=period factor=2156220

# Example 2: Linear 16-bit Big-Endian (e.g. many Acer/MSI/Clevo laptops)
sudo modprobe ec_fan_hwmon fan1_reg=0x13 reg_width=16 big_endian=1 mode=linear factor=1
~~~

To persist custom options across reboots, create `/etc/modprobe.d/ec-fan-hwmon.conf`:
~~~text
options ec_fan_hwmon fan1_reg=0x66 fan2_reg=0x68 reg_width=16 mode=period factor=2156220
~~~

And enable auto-load at boot:
~~~bash
echo "ec_fan_hwmon" | sudo tee /etc/modules-load.d/ec-fan-hwmon.conf
~~~

## License
GPL-2.0-or-later
