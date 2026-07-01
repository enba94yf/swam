// Usage: d8 wasm_runner_d8.js -- <module.wasm>
(function main(rawArgs) {
  'use strict';

  var file = rawArgs[0];
  if (!file) {
    print('usage: d8 wasm_runner_d8.js -- <file.wasm>');
    quit(1);
  }

  try {
    var buf = readbuffer(file);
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
})(Array.prototype.slice.call(arguments));
