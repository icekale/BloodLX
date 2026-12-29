// Its request handler never returns: the host must stop it at its deadline.
lx.on(lx.EVENT_NAMES.request, function () {
  while (true) {}
});
