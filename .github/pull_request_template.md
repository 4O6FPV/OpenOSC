## Related issue

<!-- Replace this comment with a line that names an existing bve/OpenOSC issue.
Use Fixes #123 to close the issue on merge or Refs #123 to keep it open.
If there is no matching issue, please open one first. -->

## What this changes

<!-- Describe the change and why it is needed. -->

## Testing

- [ ] `pio run` builds all four environments without new warnings
- [ ] Tested on ZT703S
- [ ] Tested on ZT706S
- [ ] Not tested on hardware (explain why)

<!-- Describe what you checked on the device. -->

## Checklist

- [ ] I am confident that this feature cannot be implemented using the [OpenOSC plugin system](https://github.com/bve/OpenOSC/wiki/Writing-a-Plugin#can-i-build-this-as-a-plugin).
- [ ] The change does not write to the factory block (`0x08000000`–`0x0801FFFF`)
- [ ] `vendor/` is unchanged, or a third-party component is updated as a whole
- [ ] README updated if the behaviour or the installation changed
- [ ] I have read and agree to the [contribution licensing terms](https://github.com/bve/OpenOSC/blob/main/CONTRIBUTING.md#contribution-licensing) and license the original material in my contribution under the MIT License.
