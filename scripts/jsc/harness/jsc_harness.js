// Minimal Wasm harness for JSC shell.
// Usage: jsc jsc_harness.js -- <module.wasm> <markers-file>

(function main() {
  'use strict';

  if (typeof readFile !== 'function') {
    print('jsc_harness: readFile() not available');
    quit(1);
  }

  if (typeof WebAssembly === 'undefined') {
    print('jsc_harness: WebAssembly not available');
    quit(1);
  }

  let args = [];
  if (typeof globalThis !== 'undefined' && globalThis.arguments !== undefined) {
    const a = globalThis.arguments;
    if (Array.isArray(a)) args = a;
    else if (typeof a.length === 'number') args = Array.from(a);
  } else if (typeof scriptArguments !== 'undefined') {
    args = Array.from(scriptArguments);
  }

  if (args.length < 1) {
    print('usage: jsc jsc_harness.js -- <wasm-file> <markers-file>');
    quit(1);
  }

  const wasmPath = args[0];
  const markersPath = (args.length > 1 && args[1]) ? args[1] : '/tmp/swam_markers.txt';

  function reportSwamMarkers(instance) {
    if (!instance || !instance.exports || instance.exports.__swam_marker_before === undefined) {
      return;
    }

    const before = instance.exports.__swam_marker_before.value >>> 0;
    const afterVal =
      instance.exports.__swam_marker_after !== undefined
        ? (instance.exports.__swam_marker_after.value >>> 0)
        : 0;
    const line = before + ' ' + afterVal + '\n';

    try {
      if (typeof writeFile === 'function') {
        writeFile(markersPath, line);
      } else {
        print('SWAM:' + before + ':' + afterVal);
      }
    } catch (markerErr) {
      print('SWAM:' + before + ':' + afterVal);
    }
  }

  function toArrayBuffer(data) {
    if (data instanceof ArrayBuffer) {
      return data;
    }
    if (ArrayBuffer.isView(data)) {
      return data.buffer.slice(data.byteOffset, data.byteOffset + data.byteLength);
    }
    if (typeof data === 'string') {
      const view = new Uint8Array(data.length);
      for (let i = 0; i < data.length; i += 1) {
        view[i] = data.charCodeAt(i) & 0xff;
      }
      return view.buffer;
    }
    throw new Error('Unsupported readFile return type: ' + (typeof data));
  }

  function loadBinary(path) {
    const raw = readFile(path, 'binary');
    if (raw === null || raw === undefined) {
      throw new Error('Failed to read file: ' + path);
    }
    return new Uint8Array(toArrayBuffer(raw));
  }

  try {
    const bytes = loadBinary(wasmPath);
    if (!WebAssembly.validate(bytes)) {
      print('invalid wasm module');
      quit(1);
    }

    const module = new WebAssembly.Module(bytes);
    const instance = new WebAssembly.Instance(module, {});

    if (!instance.exports || typeof instance.exports.main !== 'function') {
      print('missing exports.main');
      quit(1);
    }

    let result;
    try {
      result = instance.exports.main();
    } catch (err) {
      reportSwamMarkers(instance);
      throw err;
    }
    reportSwamMarkers(instance);
    if (typeof result !== 'undefined') {
      print(result);
    }
  } catch (err) {
    print('jsc_harness error: ' + err);
    quit(1);
  }
})();

