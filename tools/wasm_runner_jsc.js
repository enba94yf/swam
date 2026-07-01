// Usage: jsc wasm_runner_jsc.js -- <module.wasm>
(function main() {
  'use strict';

  function getArgs() {
    if (typeof globalThis !== 'undefined' && globalThis.arguments !== undefined) {
      return Array.prototype.slice.call(globalThis.arguments);
    }
    if (typeof scriptArguments !== 'undefined') {
      return Array.prototype.slice.call(scriptArguments);
    }
    return [];
  }

  function toBufferSource(data) {
    if (data instanceof ArrayBuffer) {
      return data;
    }
    if (ArrayBuffer.isView(data)) {
      return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
    }
    if (typeof data === 'string') {
      var bytes = new Uint8Array(data.length);
      for (var i = 0; i < data.length; i += 1) {
        bytes[i] = data.charCodeAt(i) & 0xff;
      }
      return bytes;
    }
    throw new Error('unsupported binary input');
  }

  function writeTrap(message) {
    if (typeof debug === 'function') {
      debug(message);
    } else {
      print(message);
    }
  }

  var rawArgs = getArgs();
  var sep = rawArgs.indexOf('--');
  var file = sep >= 0 ? rawArgs[sep + 1] : rawArgs[0];
  if (!file) {
    print('usage: jsc wasm_runner_jsc.js -- <file.wasm>');
    quit(1);
  }

  try {
    var data = readFile(file, 'binary');
    var buf = toBufferSource(data);
    var mod = new WebAssembly.Module(buf);
    var inst = new WebAssembly.Instance(mod, {});
    if (typeof inst.exports.main === 'function') {
      var result = inst.exports.main();
      if (result !== undefined) {
        print('SWAM_RET: ' + String(result));
      }
    }
    quit(0);
  } catch (e) {
    writeTrap('trap: ' + (e && e.message ? e.message : String(e)));
    quit(1);
  }
})();
