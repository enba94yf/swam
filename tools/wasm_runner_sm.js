// Usage: js wasm_runner_sm.js <module.wasm>
(function main(rawArgs) {
  'use strict';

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

  var file = rawArgs[0];
  if (!file) {
    print('usage: js wasm_runner_sm.js <file.wasm>');
    quit(1);
  }

  try {
    var buf = toBufferSource(read(file, 'binary'));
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
    var message = 'trap: ' + (e && e.message ? e.message : String(e));
    if (typeof printErr === 'function') {
      printErr(message);
    } else {
      print(message);
    }
    quit(1);
  }
})(typeof scriptArgs !== 'undefined' ? Array.prototype.slice.call(scriptArgs) : []);
