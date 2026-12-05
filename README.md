# ec-fan-hwmon

A small, read-only Linux `hwmon` kernel module that reads laptop fan speeds directly from ACPI Embedded Controller (EC) registers.

On some laptops (especially gaming models), the built-in WMI or ACPI driver either reports `0 RPM` or does not expose the GPU fan at all. This module reads the tachometer registers directly and exposes them to the standard Linux `hwmon` interface, so tools like `lm-sensors`, GNOME Vitals, KDE System Monitor, and MangoHud can pick them up.

This driver is strictly read-only. It only calls `ec_read()` and never writes to the EC or changes your firmware fan curves.

## Supported Laptops (Auto-Detected via DMI)

| Vendor | Model | Fan 1 (CPU) | Fan 2 (GPU) | Format | Formula |
| :--- | :--- | :---: | :---: | :---: | :---: |
| ASUSTeK COMPUTER INC. | ASUS TUF Gaming F15 (FX506LH) | `0x66` | `0x68` | 16-bit LE | `2156220 / raw` |
| LENOVO | IdeaPad L3 15IML05 (`81Y3`) | `0x06` | — | 8-bit | `raw * 100` |

If you get it working on another laptop using custom parameters, feel free to open an issue or a pull request so it can be added to the DMI table.

## Requirements

You will need your kernel headers, basic build tools, `dkms`, and `lm-sensors`:

- Fedora / RHEL:
  ```bash
  sudo dnf install dkms kernel-devel kernel-headers gcc make lm_sensors
  ```
- Ubuntu / Debian:
  ```bash
  sudo apt install dkms linux-headers-$(uname -r) build-essential lm-sensors
  ```
- Arch Linux:
  ```bash
  sudo pacman -S dkms linux-headers base-devel lm_sensors
  ```

## Installation (DKMS)

```bash
git clone https://github.com/naseridev/ec-fan-hwmon.git
cd ec-fan-hwmon

sudo cp -r . /usr/src/ec-fan-hwmon-1.0.0
sudo dkms add -m ec-fan-hwmon -v 1.0.0
sudo dkms build -m ec-fan-hwmon -v 1.0.0
sudo dkms install -m ec-fan-hwmon -v 1.0.0
```

Load the module and check the output with `sensors`:

```bash
sudo modprobe ec_fan_hwmon
sensors
```

To load the module automatically on boot:

```bash
echo "ec_fan_hwmon" | sudo tee /etc/modules-load.d/ec-fan-hwmon.conf
```

### Uninstall

```bash
sudo modprobe -r ec_fan_hwmon
sudo dkms remove -m ec-fan-hwmon -v 1.0.0 --all
sudo rm -rf /usr/src/ec-fan-hwmon-1.0.0
sudo rm -f /etc/modules-load.d/ec-fan-hwmon.conf /etc/modprobe.d/ec-fan-hwmon.conf
```

## Using on Other Laptops

If your laptop is not in the DMI table yet, you do not need to edit or recompile the code. You can pass your EC register addresses and conversion settings as module parameters.

### Module Parameters

| Parameter | Type | Default | Description |
| :--- | :---: | :---: | :--- |
| `fan1_reg` | `int` | `-1` | EC register address for Fan 1 (for example `0x66`). Use `-1` to disable. |
| `fan2_reg` | `int` | `-1` | EC register address for Fan 2 (for example `0x68`). Use `-1` to disable. |
| `reg_width` | `int` | `16` | Register width in bits (`8` or `16`). |
| `big_endian` | `bool` | `0` | Byte order for 16-bit reads (`0` = Little-Endian, `1` = Big-Endian). |
| `mode` | `string` | `"period"` | Formula to use: `"period"` (`factor / raw`) or `"linear"` (`raw * factor`). |
| `factor` | `uint` | `2156220` | Constant used by the selected formula. |
| `fan1_label` | `string` | `"CPU Fan"` | Label shown in `sensors` for Fan 1. |
| `fan2_label` | `string` | `"GPU Fan"` | Label shown in `sensors` for Fan 2. |

### Examples

16-bit Little-Endian period counter (common on ASUS models):
```bash
sudo modprobe ec_fan_hwmon fan1_reg=0x66 fan2_reg=0x68 reg_width=16 mode=period factor=2156220
```

16-bit Big-Endian linear value (common on Acer, MSI, and Clevo models):
```bash
sudo modprobe ec_fan_hwmon fan1_reg=0x13 reg_width=16 big_endian=1 mode=linear factor=1
```

Single 8-bit fan register with a custom label:
```bash
sudo modprobe ec_fan_hwmon fan1_reg=0x93 fan2_reg=-1 reg_width=8 mode=linear factor=100 fan1_label="System Fan"
```

If you want to try different parameters, unload the module first:
```bash
sudo modprobe -r ec_fan_hwmon
```

### Saving Custom Parameters Across Reboots

Once you find the right values for your laptop, save them in `/etc/modprobe.d/ec-fan-hwmon.conf`:

```bash
echo "options ec_fan_hwmon fan1_reg=0x66 fan2_reg=0x68 reg_width=16 mode=period factor=2156220" | sudo tee /etc/modprobe.d/ec-fan-hwmon.conf
echo "ec_fan_hwmon" | sudo tee /etc/modules-load.d/ec-fan-hwmon.conf
```

## Finding Your EC Registers

If you do not know which EC registers store the fan speed on your laptop:

1. Load `ec_sys` and watch the live EC dump:
   ```bash
   sudo modprobe ec_sys
   watch -n 1 "sudo hexdump -C /sys/kernel/debug/ec/ec0/io"
   ```
2. Put a brief load on the CPU or GPU (or switch fan profiles) so the fan speed changes.
3. Look for bytes that change along with the fan speed:
   - If the raw value goes up as the fan gets faster, use `mode=linear`.
   - If the raw value goes down as the fan gets faster, it is a period counter, so use `mode=period` (usually with `factor=2156220`).
   - If two adjacent bytes change together (such as `0x66` and `0x67`), set `reg_width=16` and pass the lower address (`0x66`). If only one byte changes, set `reg_width=8`.

You can also check existing laptop configs in [NBFC-Linux](https://github.com/nbfc-linux/nbfc-linux) or inspect the EC table on Windows using RWEverything.

## Troubleshooting

- **`Operation not permitted` when loading the module:**
  This usually happens when Secure Boot is enabled. Sign the DKMS module with a Machine Owner Key (MOK) using `mokutil --import` and reboot.
- **Fans show `0 RPM` when idle:**
  Many laptops turn off their fans completely at low temperatures (for example, under 40 C). Run a short workload to verify that the RPM updates once the fans spin up.
- **Hiding a broken `0 RPM` vendor sensor in `lm-sensors`:**
  If your vendor driver (such as `asus-isa-0000`) still shows a stuck `0 RPM` sensor in `sensors`, you can ignore it:
  ```bash
  sudo tee /etc/sensors.d/asus-ignore-fan.conf << 'EOF'
  chip "asus-isa-*"
      ignore fan1
  EOF
  ```

## Adding Your Laptop

To add out-of-the-box support for your laptop, grab your DMI strings:

```bash
cat /sys/class/dmi/id/sys_vendor
cat /sys/class/dmi/id/product_name
```

Then open an [issue](https://github.com/naseridev/ec-fan-hwmon/issues) or submit a pull request adding your `ec_fan_config` and DMI entry to `ec_fan_dmi_table` in `ec_fan_hwmon.c`.

## License

GPL-3.0