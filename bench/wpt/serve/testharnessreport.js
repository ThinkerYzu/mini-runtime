// The runner's reporter (bench/wpt_run.py), served by wptserve in place of WPT's own
// /resources/testharnessreport.js: one console line with every result, as wptrunner's reporter
// hands them to its executor.
(function() {
  setup({explicit_timeout: false, output: false});
  add_completion_callback(function(tests, status) {
    var out = {status: status.status, message: status.message || null,
               tests: tests.map(function(t) { return {name: t.name, status: t.status, message: t.message || null}; })};
    console.log("WPTRESULT " + JSON.stringify(out));
  });
})();
