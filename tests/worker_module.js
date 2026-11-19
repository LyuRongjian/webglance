import { mul } from './worker_module_dep.js';
self.onmessage = function (e) { postMessage({ result: mul(e.data.n) }); };
