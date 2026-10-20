# power-profiles-daemon

Makes power profiles handling available over D-Bus.

## Installation

```sh
meson setup _build -Dprefix=/usr
ninja -C _build install
```

It requires libgudev, systemd and polkit-gobject.

## Introduction

power-profiles-daemon offers to modify system behavior based upon user-selected
power profiles. There are 3 different power profiles, a "balanced" default mode,
a "power-saver" mode, as well as a "performance" mode. The first 2 of those are
available on every system. The "performance" mode is only available on select
systems and is implemented by different "drivers" based on the system or
systems it targets.

Generally "power-saver" mode will limit performance to save power. While in "balanced"
mode power-profiles-daemon will attempt to make changes to boost performance when
needed. In "performance" mode performance will be maximized at the expense of power.

In addition to those 2 or 3 modes (depending on the system), "actions" can be hooked
up to change the behavior of a particular device. For example, this can be used
to disable the fast-charging for some USB devices when in power-saver mode.

GNOME's Settings and shell both include interfaces to select the current mode, but
they are also expected to adjust the behavior of the desktop depending on the mode,
such as turning the screen off after inaction more aggressively when in power-saver
mode.

## How to use

There are interfaces to switch profiles in the latest versions of KDE and GNOME. Those
desktops also include more thorough integration with its low-power mode. Please check
the user guides for each of them for details.

power-profiles-daemon also ships with a command-line utility called `powerprofilesctl`
which can be used for scripting, as it allows getting and setting the active profile,
listing the available profiles, and launching commands while holding the performance
or the power-saver profile.

For example, this will be useful to avoid manual switching profiles while compiling
large projects:

```sh
powerprofilesctl launch make
```

If you're a developer, you might also want to use GLib's [`GPowerProfileMonitor`](https://docs.gtk.org/gio/iface.PowerProfileMonitor.html)
through C, or one of its bindings, so your application can react to the user requesting
a low-power mode.

## Configuring actions

Some users may have preferences to disable some actions or enable others. For example, some users may want to disable the panel power savings on AMD-based machines. Actions available are discovered by running:

  ```sh
  powerprofilesctl list-actions
  ```

Actions can be enabled or disabled by running:

  ```sh
  powerprofilesctl configure-action <action> --enable
  powerprofilesctl configure-action <action> --disable
  ```

## Dynamic profile and action changes

Some actions and profiles have the ability to respond to changes to the battery
level and state of the AC adapter on the system.  These change events are triggered
by upower.

If you would prefer not let any of these dynamic changes happen you can disable
upower support by running:

  ```sh
  powerprofilesctl configure-battery-aware --disable
  ```

If disabled, it can be re-renabled using:

  ```sh
  powerprofilesctl configure-battery-aware --enable
  ```

## Conflicts

If `power-profiles-daemon` refuses to start, it's likely that you have [a conflicting
service installed and running](data/power-profiles-daemon.service.in#L3), or your
distribution ships [a version of tlp that actively breaks power-profiles-daemon](https://bugzilla.redhat.com/show_bug.cgi?id=2028701#c11),
or you use the [upstream package](https://github.com/linrunner/TLP/commit/6a9388e1af95051a90a33b4014af1158dfa241f6).

```sh
systemctl unmask power-profiles-daemon.service
systemctl start power-profiles-daemon.service
```

## Debugging

You can now check which mode is in use, and which ones are available by running:

```sh
powerprofilesctl
```

You can change the selected profile by running (change `power-saver` for the
chosen profile):

```sh
powerprofilesctl set power-saver
```

You can check the current configuration which will be restored on
reboot in `/var/lib/power-profiles-daemon/state.ini`.

Those commands are also available through the D-Bus interface:

```sh
gdbus introspect --system --dest org.freedesktop.UPower.PowerProfiles \
  --object-path /org/freedesktop/UPower/PowerProfiles
gdbus call --system --dest org.freedesktop.UPower.PowerProfiles \
  --object-path /org/freedesktop/UPower/PowerProfiles \
  --method org.freedesktop.DBus.Properties.Set 'org.freedesktop.UPower.PowerProfiles' \
  'ActiveProfile' "<'power-saver'>"
```

If that doesn't work, please file an issue, attach the output of:

```sh
sudo /usr/libexec/power-profiles-daemon -r -vv
```

## Operations on Intel-based machines

The "driver" for making the hardware act on the user-selected power profile on Intel
CPU-based machines is based on the [Intel P-State scaling driver](https://www.kernel.org/doc/html/v5.17/admin-guide/pm/intel_pstate.html)
or the Energy Performance Bias (EPB) feature if available.

It is only used if the CPU supports either hardware-managed P-states (HWP)
or Energy Performance Bias (EPB).

Example of a system without `platform_profile support` but with `active` P-State
operation mode:

```sh
$ cat /sys/firmware/acpi/platform_profile_choices
cat: /sys/firmware/acpi/platform_profile_choices: No such file or directory
$ cat /sys/devices/system/cpu/intel_pstate/status
active
```

Example of a system with `EPB` support:

```sh
$ cat /sys/devices/system/cpu/cpu0/power/energy_perf_bias
0
```

If the Intel P-State scaling driver is in `passive` mode, either because the system doesn't
support HWP, or the administrator has disabled it, and `EPB` isn't available, then the
placeholder driver will be used, and there won't be a performance mode.

Finally, if the Intel P-State scaling driver is used in `active` mode, the P-State
scaling governor will be changed to `powersave` as it is the only P-State scaling
governor that allows for the "Energy vs Performance Hints" to be taken into consideration,
ie. the only P-State scaling governor that allows HWP to work.

For more information, please refer to the [Intel P-State scaling driver documentation](https://www.kernel.org/doc/html/v5.17/admin-guide/pm/intel_pstate.html)
and the [Intel Performance and Energy Bias Hint](https://www.kernel.org/doc/html/v5.17/admin-guide/pm/intel_epb.html).

## Operations on AMD-based machines

### CPU power savings

The "driver" for making the hardware act on the user-selected power profile on AMD CPU-based
machines is based on the [AMD P-State scaling driver](https://www.kernel.org/doc/html/v6.3/admin-guide/pm/amd-pstate.html)
if available.

It is only used if the CPU supports Collaborative Processor Performance
Control (CPPC), the machine is a laptop or workstation and the
AMD P-State scaling driver is in `active` mode.

Example of a system without `platform_profile` support but with `active` P-State
operation mode:

```sh
$ cat /sys/firmware/acpi/platform_profile_choices
cat: /sys/firmware/acpi/platform_profile_choices: No such file or directory
$ cat /sys/devices/system/cpu/amd_pstate/status
active
```

If the AMD P-State scaling driver is not loaded or is not in `active` mode, then
the placeholder driver will be used, and there won't be a performance mode.

Finally, if the AMD P-State scaling driver is used in `active` mode, the P-State
scaling governor will be changed to `powersave` as it is the only P-State scaling
governor that allows for the "Energy vs Performance Hints" to be taken into consideration.

For more information, please refer to the [AMD P-State scaling driver documentation](https://www.kernel.org/doc/html/v6.3/admin-guide/pm/amd-pstate.html).

### Panel power savings

Laptops with integrated Radeon graphics have a dedicated hardware function
to decrease panel power consumption in exchange for color accuracy. This
function is used by default when the system is on battery and the user has
selected the "balanced" or "power-saver" profiles.

This is disabled by default, but can be enabled by running:

```sh
powerprofilesctl configure-action amdgpu_panel_power --enable
```

The level, from 0 (off) to 4, depends on the profile and the battery charge.
"power-saver" uses 0 at 50% and above, 1 above 30%, 2 above 20% and 3 at 20%
and below. "balanced" uses 0 at 30% and above, then 1. "performance" uses 0.

To use one level per profile whatever the charge, set it in
`/etc/power-profiles-daemon.conf` or a drop-in (see
[below](#multiple-driver-and-multiple-action-operations)):

```ini
[amdgpu_panel_power]
PowerSaverLevel=4
BalancedLevel=1
```

`PerformanceLevel` works the same way. A profile without a key keeps the
steps above. On AC the level is 0. The levels come from UPower's battery state,
so after `configure-battery-aware --disable` the action stops changing the
level, and the panel keeps the last one it set. The daemon reads the levels at
startup, so restart it after a change.

### AMDGPU Dynamic power management

The AMDGPU driver has a feature called Dynamic power management that can be [manipulated](https://www.kernel.org/doc/html/v6.10/gpu/amdgpu/thermal.html#power-dpm-force-performance-level) to force clocks to a lower state when the user has selected the "power-saver" profile.

This action is not enabled by default, and if desired can be
enabled using `powerprofilesctl`:

```sh
powerprofilesctl configure-action amdgpu_dpm --enable
```

## Operations on other machines

On Apple Silicon machines, which use the `apple-cpufreq` scaling driver, the
"driver" for making the CPU act on the user-selected power profile is based on
the [frequency boost switch](https://docs.kernel.org/admin-guide/pm/cpufreq.html#frequency-boost-support)
of the CPU frequency scaling subsystem.

It is only used if every CPU frequency policy uses a scaling driver where
turning boost off is known to cap the CPU at its sustainable frequency,
currently only `apple-cpufreq`, and the boost switch exists and can be written:

```sh
$ cat /sys/devices/system/cpu/cpufreq/policy*/scaling_driver
apple-cpufreq
apple-cpufreq
apple-cpufreq
$ cat /sys/devices/system/cpu/cpufreq/boost
1
```

Any other machine, including every x86 machine, keeps the driver it uses
today.

The "power-saver" profile turns boost off, which keeps the CPU at or below its
highest sustainable frequency. The "balanced" and "performance" profiles turn
it on. The scaling governor is not changed. The boost switch has no setting
that depends on the power source, so it follows the selected profile on
battery and on AC alike.

## Multiple driver and multiple action operations

Power-profiles daemon will load all supported drivers and actions by default.
If you have a problem with a given driver or action, you can block it in
`/etc/power-profiles-daemon.conf`:

```ini
[Daemon]
BlockDrivers=platform_profile
BlockActions=trickle_charge
```

Both keys take a list separated by `;`. The daemon ignores spaces around each
name. A blocked action can't be turned on with `powerprofilesctl
configure-action` until the block is removed.

The daemon looks in `/etc`, `/run` and `<prefix>/lib`, in that order, as systemd
does. `<prefix>` is the install prefix, so a build configured with
`--prefix=/usr` reads `/usr/lib`. The daemon reads the first
`power-profiles-daemon.conf` it finds, then every file ending in `.conf` in each
`power-profiles-daemon.conf.d/` directory, in name order. A key in a later file
replaces the same key in an earlier one.

Distributions should put their defaults in `<prefix>/lib` and leave `/etc` to
the administrator. A drop-in replaces any drop-in with the same name further
down the list, so one in `/etc` overrides a distribution's file of the same name
in `<prefix>/lib`. An empty file or a symlink to `/dev/null` masks a drop-in or
a main file further down the list.

The daemon skips names that start with a dot. It also skips drop-ins that
aren't regular files, with a warning, and a skipped drop-in masks nothing. A
regular drop-in that can't be read or parsed gets a warning but still hides one
with the same name further down the list. A main file that exists but can't be
used, even one that isn't a regular file, also gets a warning and still counts
as found. So a broken main file in `/etc` doesn't fall back to the one in
`<prefix>/lib`.

Unknown groups and keys get a warning as well, and so do blocked names that
match no driver or action. Check the log if a setting seems to have no effect.

The daemon reads these files once, at startup. Restart it after a change:

```sh
sudo systemctl try-restart power-profiles-daemon.service
```

To block a driver or an action for a single run, for example to check whether
it causes a problem, start the daemon by hand with `--block-driver` or
`--block-action`. Each takes one name and can be repeated:

```sh
sudo /usr/libexec/power-profiles-daemon -r --block-driver=platform_profile --block-action=trickle_charge
```

`-r` replaces the running instance. The options add to what the files block,
and they last until the daemon stops. systemd doesn't restart the service
afterwards, but the next client that talks to the daemon, such as
`powerprofilesctl`, starts it again. The path differs between distributions:
`systemctl cat power-profiles-daemon` shows yours on the `ExecStart=` line.

## Testing

If you don't have hardware that can support the performance mode, or the degraded mode
you can manually run the `power-profiles-daemon` binary as `root` with the environment
variable `POWER_PROFILE_DAEMON_FAKE_DRIVER` set to 1. For example:

```sh
sudo POWER_PROFILE_DAEMON_FAKE_DRIVER=1 /usr/libexec/power-profiles-daemon -r -v
```

## References

- [Use Low Power Mode to save battery life on your iPhone (iOS)](https://support.apple.com/en-us/HT205234)
- [lowPowerModeEnabled (iOS)](https://developer.apple.com/documentation/foundation/nsprocessinfo/1617047-lowpowermodeenabled?language=objc)
- [React to Low Power Mode on iPhones (iOS)](https://developer.apple.com/library/archive/documentation/Performance/Conceptual/EnergyGuide-iOS/LowPowerMode.html#//apple_ref/doc/uid/TP40015243-CH31)
- [[S]ettings that use less battery (Android)](https://support.google.com/android/answer/7664692?hl=en&visit_id=637297348326801871-2263015427&rd=1)
- [EnergySaverStatus Enum (Windows)](https://docs.microsoft.com/en-us/uwp/api/windows.system.power.energysaverstatus?view=winrt-19041)

## Why power-profiles-daemon

The power-profiles-daemon project was created to help provide a solution for
two separate use cases, for desktops, laptops, and other devices running a
“traditional Linux desktop”.

The first one is a "Low Power" mode, that users could toggle themselves, or
have the system toggle for them, with the intent to save battery. Mobile
devices running iOS and Android have had a similar feature available to
end-users and application developers alike.

The second use case was to allow a "Performance" mode on systems where the
hardware maker would provide and design such a mode. The idea is that the
Linux kernel would provide a way to access this mode which usually only
exists as a configuration option in some machines' "UEFI Setup" screen.

This second use case is the reason why we didn't implement the "Low Power"
mode in UPower, [as was originally discussed](https://gitlab.freedesktop.org/upower/upower/-/issues/102).

As the daemon would change kernel settings, we would need to run it as root,
and make its API available over D-Bus, as has been customary for more than
10 years. We would also design that API to be as easily usable to build
graphical interfaces as possible.

## Why not

This section will contain explanations of why this new daemon was written
rather than re-using, or modifying an existing one. Each project obviously
has its own goals and needs, and those comparisons are not meant as a slight
on the project.

As the code bases for both those projects listed and power-profiles-daemon are
ever evolving, the comments were understood to be correct when made.

### [thermald](https://01.org/linux-thermal-daemon/documentation/introduction-thermal-daemon)

thermald only works on Intel CPUs, and is very focused on allowing maximum
performance based on a "maximum temperature" for the system. As such, it
could be seen as complementary to power-profiles-daemon.

### [tuned](https://github.com/redhat-performance/tuned/) and [TLP](https://linrunner.de/tlp/)

Both projects have similar goals, allowing for tweaks to be applied, for
a variety of workloads that goes far beyond the workloads and use cases
that power-profiles-daemon targets.

A fair number of the tweaks that could apply to devices running GNOME or
another free desktop are either potentially destructive (eg. some of the
SATA power-saving mode resulting in corrupted data), or working well
enough to be put into place by default (eg. audio codec power-saving), even
if we need to disable the power saving on some hardware that reacts
badly to it.

Both are good projects to use for the purpose of experimenting with particular
settings to see if they'd be something that can be implemented by default,
or to put some fine-grained, static, policies in place on server-type workloads
which are not as fluid and changing as desktop workloads can be.

### [auto-cpufreq](https://github.com/AdnanHodzic/auto-cpufreq)

It doesn't take user-intent into account, doesn't have a D-Bus interface and
seems to want to work automatically by monitoring the CPU usage, which kind
of goes against a user's wishes as a user might still want to conserve as
much energy as possible under high-CPU usage.

### [slimbookbattery](https://launchpad.net/~slimbook)

This is **not** free software (*Source code available but not modifiable
without express authorization.*). The application does a lot of things in
addition to the "3 profiles" selection:

- replaces part of the suspend mechanism with its own hybrid sleep implementation
  (systemd already implements one)
- implements charging limits for batteries
- implements some power saving tricks, which could also be implemented

A lot of those power-saving tricks could be analyzed and used, but we
obviously can't rely on "source available" software for our free desktops.

### [system76-power](https://github.com/pop-os/system76-power)

Very similar project to power-profiles-daemon but goes much more into the weeds
in terms of power-saving/performance implementation.

It has a D-Bus API for choosing different power profiles, and applies a number
of settings based on the profile selected. Most of the interesting settings are
already upstreamed ([SATA power tweaks](https://hansdegoede.livejournal.com/18412.html)),
should be upstreamed to the vanilla kernel if possible (PCI power-savings), or
are things we already implement (Intel P-State).

It could without a doubt have been used as a base for power-profiles-daemon if it
was more of an upstream project instead of a PopOS!/System76 project.

### [asusctl](https://gitlab.com/asus-linux/asusctl/)

It provides an interface to a number of ASUS-specific features which isn't directly
relevant to power-profiles-daemon like handling keyboard LED settings, or setting
battery charge limits. The functionality that was relevant got moved to the asus-wmi
kernel driver during the 5.14 kernel development cycle, where power-profiles-daemon
can consume it. The 2 daemons are now complementary.
