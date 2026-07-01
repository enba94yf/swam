// V8 Wasm harness used by the benchmark matrix.
// Usage: d8 v8_harness.js -- <module.wasm> <markers-file>
// The harness reads the wasm module, instantiates it, and calls `exports.main()` if present.

(function main(rawArgs) {
  function resolveMarkersPath() {
    if (rawArgs.length > 1 && rawArgs[1]) {
      return rawArgs[1];
    }

    if (typeof os !== 'undefined' && os && typeof os.getenv === 'function') {
      var envMarkersPath = os.getenv('SWAM_MARKERS_FILE');
      if (typeof envMarkersPath === 'string' && envMarkersPath.length > 0) {
        return envMarkersPath;
      }
    }

    return '/tmp/swam_markers.txt';
  }

  function reportSwamMarkers(instance) {
    if (!instance || !instance.exports || instance.exports.__swam_marker_before === undefined) {
      return;
    }

    var before = instance.exports.__swam_marker_before.value >>> 0;
    var afterVal = 0;
    if (instance.exports.__swam_marker_after !== undefined) {
      afterVal = instance.exports.__swam_marker_after.value >>> 0;
    }

    var markersPath = resolveMarkersPath();
    var line = before + ' ' + afterVal + '\n';
    try {
      if (typeof writeFile === 'function') {
        writeFile(markersPath, line);
      } else {
        print('SWAM:' + before + ':' + afterVal);
      }
    } catch (markerError) {
      print('SWAM:' + before + ':' + afterVal);
    }
  }

  if (rawArgs.length === 0) {
    print('Usage: d8 v8_harness.js -- <wasm-file> <markers-file>');
    quit(1);
  }
  const filename = rawArgs[0];
  let buffer;
  try {
    buffer = readbuffer(filename);
  } catch (e) {
    print('fail: read ' + filename + ': ' + e);
    quit(1);
  }

  try {
    const module = new WebAssembly.Module(buffer);
    const instance = new WebAssembly.Instance(module, {});
    if (typeof instance.exports.main === 'function') {
      let result;
      try {
        result = instance.exports.main();
      } catch (e) {
        reportSwamMarkers(instance);
        throw e;
      }
      reportSwamMarkers(instance);
      if (result !== undefined) print(result);
    }
  } catch (e) {
    print('trap: ' + e);
    const isWasmError =
      (typeof WebAssembly !== 'undefined') &&
      (e instanceof WebAssembly.CompileError ||
       e instanceof WebAssembly.LinkError ||
       e instanceof WebAssembly.RuntimeError);
    quit(isWasmError ? 0 : 1);
  }
})(arguments);

