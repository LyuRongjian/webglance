importScripts('worker_imported.js');
self.addEventListener('message', function (e) {
  postMessage({ imported: self.importedValue, sum: e.data.a + self.importedValue });
});
