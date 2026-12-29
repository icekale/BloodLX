// Its request handler starts a promise chain that never ends and returns a promise that never settles: the host must stop the chain at its deadline.
lx.on(lx.EVENT_NAMES.request, function () {
  function again() { Promise.resolve().then(again); }
  again();
  return new Promise(function () {});
});
