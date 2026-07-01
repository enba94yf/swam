// SpiderMonkey Wasm harness used by the benchmark matrix.
//
// Usage:
//   js spidermonkey_harness.js <wasm-file>
//
// The harness loads the wasm file, instantiates it and, if available, calls
// `instance.exports.main()` with no arguments.
//
// If SWAM marker globals are present, the harness writes them to the path in
// SWAM_MARKERS_FILE (or /tmp/swam_markers.txt).

if (typeof read !== 'function') {
  throw new Error('SpiderMonkey shell "read" function is not available');
}

var args = (typeof scriptArgs !== 'undefined') ? scriptArgs : [];
if (!args || args.length < 1) {
  print('Usage: js spidermonkey_harness.js <wasm-file>');
  quit(1);
}

var wasmPath = args[0];
var buf = read(wasmPath, 'binary');

if (!(buf instanceof Uint8Array)) {
  // Some shells return string; convert to Uint8Array.
  var s = buf;
  buf = new Uint8Array(s.length);
  for (var i = 0; i < s.length; i++) buf[i] = s.charCodeAt(i) & 0xff;
}

if (!WebAssembly.validate(buf)) {
  // Invalid modules are treated as non-crashing behavior in our matrix.
  quit(0);
}

function reportSwamMarkers(instance) {
  if (!instance || !instance.exports || instance.exports.__swam_marker_before === undefined) {
    return;
  }

  var markersPath = (typeof os !== 'undefined' && os.getenv)
    ? os.getenv('SWAM_MARKERS_FILE')
    : '/tmp/swam_markers.txt';
  if (!markersPath) {
    markersPath = '/tmp/swam_markers.txt';
  }
  var before = instance.exports.__swam_marker_before.value >>> 0;
  var afterVal = 0;
  if (instance.exports.__swam_marker_after !== undefined) {
    afterVal = instance.exports.__swam_marker_after.value >>> 0;
  }

  var line = before + ' ' + afterVal + '\n';
  try {
    if (typeof os !== 'undefined' && os && os.file &&
        typeof os.file.writeTypedArrayToFile === 'function') {
      var bytes = new Uint8Array(line.length);
      for (var i = 0; i < line.length; i++) {
        bytes[i] = line.charCodeAt(i) & 0xff;
      }
      os.file.writeTypedArrayToFile(markersPath, bytes);
    } else {
      print('SWAM:' + before + ':' + afterVal);
    }
  } catch (markerError) {
    print('SWAM:' + before + ':' + afterVal);
  }
}

function instantiateAndRun() {
  return WebAssembly.instantiate(buf, {})
    .then(function(result) {
      var instance = result.instance || result;
      if (instance && instance.exports && typeof instance.exports.main === 'function') {
        try {
          instance.exports.main();
          reportSwamMarkers(instance);
        } catch (e) {
          reportSwamMarkers(instance);
          print('Runtime error in main:', e);
          quit(1);
        }
      }
    });
}

instantiateAndRun().then(function() {
  // Successful run.
}, function(e) {
  print('Instantiation/validation error:', e);
  quit(1);
});

