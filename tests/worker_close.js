self.onmessage = function (e) {
  postMessage({ closed: e.data.n });
  self.close();
};
