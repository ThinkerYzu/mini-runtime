// testdriver.js's backend for the runner (bench/wpt_run.py), served by wptserve in place of WPT's
// empty /resources/testdriver-vendor.js. The mini runtime performs the WebDriver actions itself:
// window.__mrtTestDriver exists only when the runner turned it on (TESTDRIVER=1; DESIGN "WebDriver
// input for the WPT runner", task df66f). Without it, everything stays not implemented, as before.
(function() {
  "use strict";
  const driverOf = context => {
    const win = context || window;
    const driver = win.__mrtTestDriver;
    if (!driver) throw new Error("the runtime's WebDriver actions are off (TESTDRIVER=1)");
    return driver;
  };
  if (!window.__mrtTestDriver) return;
  window.test_driver_internal.in_automation = true;
  window.test_driver_internal.click = function(element, coords) {
    return driverOf(element.ownerDocument.defaultView).click(element, coords);
  };
  window.test_driver_internal.send_keys = function(element, keys) {
    return driverOf(element.ownerDocument.defaultView).sendKeys(element, keys);
  };
  window.test_driver_internal.action_sequence = function(actions, context) {
    return driverOf(context).actions(actions);
  };
})();
