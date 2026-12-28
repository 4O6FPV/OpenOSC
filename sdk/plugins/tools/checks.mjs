// What the checks of a plugin's answers share.
export class PluginError extends Error {}
export const fail = message => { throw new PluginError(message); };

// A text field the plugin wrote: printable ASCII up to a NUL.
export function checkText(memory, start, size, name) {
    const bytes = memory.subarray(start, start + size), end = bytes.indexOf(0);
    if (end < 0) fail(`The output field "${name}" has no NUL.`);
    if (bytes.subarray(0, end).some(b => b < 0x20 || b > 0x7e)) fail(`The output field "${name}" is not printable ASCII.`);
}
