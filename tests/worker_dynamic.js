self.onmessage = async function (e) {
  const m = await import('./worker_module_dep.js');
  postMessage({ result: m.mul(e.data.n), dynamic: true });
};
