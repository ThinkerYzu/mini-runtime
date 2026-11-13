// The dedicated worker half of probe-shapes.html.
importScripts("../probe.js");
nbProbe(self, "worker", (rec) => postMessage(rec));
