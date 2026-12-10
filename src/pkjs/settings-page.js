// Raincheck's settings page, opened from the Pebble phone app: units, and 12- or 24-hour times.
// Built as a data: URL with the current settings filled in; Save returns them as JSON.

var HTML = [
'<!doctype html><html lang="en"><head><meta charset="utf-8">',
'<meta name="viewport" content="width=device-width, initial-scale=1">',
'<title>Raincheck</title>',
'<style>',
':root { --sky:#3d9bf0; --sky-d:#2a7fd0; --bg:#f4f8fc; --fg:#10202f; --sub:#5b6b7b; --line:#dbe5ef; }',
'* { box-sizing:border-box; }',
'body { margin:0; background:var(--bg); color:var(--fg); font:17px/1.5 -apple-system, "Segoe UI", Roboto, Helvetica, Arial, sans-serif; }',
'main { max-width:520px; margin:0 auto; padding:26px 28px 40px; }',
'h1 { font-size:34px; line-height:1.1; margin:0; font-weight:800; }',
'.kicker { margin:6px 0 22px; color:var(--sub); font-size:15px; letter-spacing:.06em; text-transform:uppercase; }',
'.card { background:#fff; border:1px solid var(--line); border-radius:14px; padding:18px 20px; margin-bottom:18px; }',
'.card h2 { font-size:13.5px; font-weight:700; color:#506070; letter-spacing:.06em; text-transform:uppercase; margin:0 0 12px; }',
'.opt { display:flex; align-items:center; gap:12px; padding:12px 14px; border:1px solid var(--line); border-radius:10px; margin-top:8px; cursor:pointer; }',
'.opt input { flex:none; width:20px; height:20px; accent-color:var(--sky); margin:0; }',
'.opt b { display:block; font-weight:700; }',
'.opt span { display:block; color:var(--sub); font-size:14.5px; }',
'.opt:has(input:checked) { border-color:var(--sky); box-shadow:0 0 0 1px var(--sky); }',
'.save { width:100%; min-height:58px; border:0; border-radius:12px; background:var(--sky); color:#fff; font:inherit; font-size:20px; font-weight:700; cursor:pointer; margin-top:6px; }',
'.save:active { background:var(--sky-d); }',
'.tip { text-align:center; color:#7b8a99; font-size:14px; margin:14px 0 0; }',
'</style></head><body><main>',
'<h1>Raincheck</h1>',
'<p class="kicker">Hand-drawn weather</p>',
'<section class="card"><h2>Units</h2>',
'<label class="opt"><input type="radio" name="units" value="us"><div><b>Fahrenheit</b><span>&deg;F, wind in mph, rain in inches</span></div></label>',
'<label class="opt"><input type="radio" name="units" value="metric"><div><b>Celsius</b><span>&deg;C, wind in km/h, rain in mm &mdash; handy for travelling</span></div></label>',
'</section>',
'<section class="card"><h2>Times</h2>',
'<label class="opt"><input type="radio" name="clock" value="0"><div><b>Same as the watch</b><span>follows the watch&rsquo;s time setting</span></div></label>',
'<label class="opt"><input type="radio" name="clock" value="1"><div><b>12-hour</b><span>Rain at 4 PM</span></div></label>',
'<label class="opt"><input type="radio" name="clock" value="2"><div><b>24-hour</b><span>Rain at 16:00</span></div></label>',
'</section>',
'<button class="save" id="save" type="button">Save</button>',
'<p class="tip">Raincheck fetches a fresh forecast in the new units as soon as you save.</p>',
'</main>',
'<script>',
'var RETURN_TO = "$$RETURN_TO$$";',
'var settings = $$SETTINGS$$;',
'(function () { var m = /[?&]return_to=([^&#]*)/.exec(location.href); if (m) RETURN_TO = decodeURIComponent(m[1]); })();',
'function pick(name, value) { var el = document.querySelector("input[name=" + name + "][value=\'" + value + "\']"); if (el) el.checked = true; }',
'pick("units", settings.metric ? "metric" : "us");',
'pick("clock", String(settings.clock || 0));',
'document.getElementById("save").addEventListener("click", function () {',
'  var units = document.querySelector("input[name=units]:checked"), clock = document.querySelector("input[name=clock]:checked");',
'  var out = { metric: !!units && units.value === "metric", clock: clock ? +clock.value : 0 };',
'  location.href = RETURN_TO + encodeURIComponent(JSON.stringify(out));',
'});',
'</script></body></html><!--'
].join('\n');

/** The settings page as a data: URL, with these settings and this return address. */
function pageUrl(settings, returnTo) {
  var html = HTML
    .replace('$$RETURN_TO$$', function () { return returnTo; })
    .replace('$$SETTINGS$$', function () { return JSON.stringify(settings || {}); });
  return 'data:text/html;charset=utf-8,' + encodeURIComponent(html);
}

module.exports = { pageUrl: pageUrl };
