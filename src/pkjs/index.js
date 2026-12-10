// Raincheck, phone side: finds where you are, fetches the forecast from Open-Meteo (free, no account) in
// Fahrenheit, mph and inches (or Celsius, km/h and mm, from the settings), and sends it to the watch in one message.
var settingsPage = require('./settings-page');

var HOURS = 24;
var SETTINGS_KEY = 'raincheck-settings';

// { metric: false, clock: 0 }: Fahrenheit, and times as the watch shows them. clock 1 = 12-hour, 2 = 24-hour.
function loadSettings() {
  try {
    var s = JSON.parse(localStorage.getItem(SETTINGS_KEY) || '{}');
    return { metric: !!s.metric, clock: s.clock === 1 || s.clock === 2 ? s.clock : 0 };
  } catch (e) {
    return { metric: false, clock: 0 };
  }
}
var DAYS = 7;

function get(url, ok, fail) {
  var xhr = new XMLHttpRequest();
  xhr.open('GET', url, true);
  xhr.timeout = 20000;
  xhr.onload = function () {
    if (xhr.status >= 200 && xhr.status < 300) {
      try { return ok(JSON.parse(xhr.responseText)); } catch (e) { return fail('Bad answer'); }
    }
    fail('Weather service error ' + xhr.status);
  };
  xhr.onerror = function () { fail('No connection'); };
  xhr.ontimeout = function () { fail('No connection'); };
  xhr.send();
}

// Signed 16-bit values as little-endian bytes (temperatures can pass 127 °F).
function int16s(list) {
  var out = [];
  list.forEach(function (v) {
    var n = Math.round(v || 0);
    if (n < 0) n += 65536;
    out.push(n & 0xff, (n >> 8) & 0xff);
  });
  return out;
}

function bytes(list, scale) {
  return list.map(function (v) {
    var n = Math.round((v || 0) * (scale || 1));
    return n < 0 ? 0 : n > 255 ? 255 : n;
  });
}

function sendError(text) {
  Pebble.sendAppMessage({ ERR: text });
}

function cityFor(lat, lon, done) {
  var url = 'https://api.bigdatacloud.net/data/reverse-geocode-client?latitude=' + lat + '&longitude=' + lon +
    '&localityLanguage=en';
  get(url, function (j) {
    done(j.city || j.locality || j.principalSubdivision || '');
  }, function () { done(''); });
}

function forecast(lat, lon) {
  var metric = loadSettings().metric;
  var units = metric ? '&temperature_unit=celsius&wind_speed_unit=kmh&precipitation_unit=mm'
                     : '&temperature_unit=fahrenheit&wind_speed_unit=mph&precipitation_unit=inch';
  var url = 'https://api.open-meteo.com/v1/forecast?latitude=' + lat + '&longitude=' + lon +
    '&current=temperature_2m,apparent_temperature,weather_code,is_day,wind_speed_10m,relative_humidity_2m' +
    '&hourly=temperature_2m,precipitation_probability,precipitation,weather_code,is_day' +
    '&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max' +
    units + '&timezone=auto&forecast_days=' + DAYS + '&forecast_hours=' + HOURS;
  get(url, function (w) {
    cityFor(lat, lon, function (city) { send(w, city); });
  }, sendError);
}

function send(w, city) {
  var c = w.current, h = w.hourly, d = w.daily, settings = loadSettings();
  // The forecast's first hour and today's weekday, in the place's own time.
  var first = String(h.time[0]);                          // "2026-12-10T14:00"
  var hour0 = parseInt(first.slice(11, 13), 10);
  var day0 = String(d.time[0]);
  var wday0 = new Date(Date.UTC(+day0.slice(0, 4), +day0.slice(5, 7) - 1, +day0.slice(8, 10))).getUTCDay();
  var msg = {
    CITY: (city || '').slice(0, 23),
    TEMP: Math.round(c.temperature_2m),
    FEELS: Math.round(c.apparent_temperature),
    CODE: c.weather_code,
    IS_DAY: c.is_day ? 1 : 0,
    HI: Math.round(d.temperature_2m_max[0]),
    LO: Math.round(d.temperature_2m_min[0]),
    WIND: Math.round(c.wind_speed_10m),
    HUMIDITY: Math.round(c.relative_humidity_2m),
    METRIC: settings.metric ? 1 : 0,
    CLOCK: settings.clock,
    UPDATED: Math.floor(Date.now() / 1000),
    HOUR0: hour0,
    WDAY0: wday0,
    H_TEMP: int16s(h.temperature_2m.slice(0, HOURS)),
    H_PROB: bytes(h.precipitation_probability.slice(0, HOURS)),
    H_RAIN: bytes(h.precipitation.slice(0, HOURS), settings.metric ? 10 : 100),  // tenths of a mm, or hundredths of an inch
    H_CODE: bytes(h.weather_code.slice(0, HOURS)),
    H_DAY: bytes(h.is_day.slice(0, HOURS)),
    D_CODE: bytes(d.weather_code.slice(0, DAYS)),
    D_PROB: bytes(d.precipitation_probability_max.slice(0, DAYS)),
    D_HI: int16s(d.temperature_2m_max.slice(0, DAYS)),
    D_LO: int16s(d.temperature_2m_min.slice(0, DAYS))
  };
  Pebble.sendAppMessage(msg, function () {
    console.log('Raincheck: forecast sent');
  }, function (e) {
    console.log('Raincheck: the watch did not take the forecast: ' + JSON.stringify(e));
  });
}

function refresh() {
  navigator.geolocation.getCurrentPosition(function (pos) {
    var lat = pos.coords.latitude.toFixed(3), lon = pos.coords.longitude.toFixed(3);
    forecast(lat, lon);
  }, function () {
    sendError('Location unavailable');
  }, { timeout: 15000, maximumAge: 10 * 60 * 1000 });
}

Pebble.addEventListener('ready', function () {
  refresh();
});

// The watch asks again when SELECT is pressed and every 30 minutes while Raincheck is open.
Pebble.addEventListener('appmessage', function (e) {
  if (e.payload && e.payload.CMD) refresh();
});

Pebble.addEventListener('showConfiguration', function () {
  // The emulator hands its own return address to the page (?return_to=…); the Pebble app uses pebblejs://close#.
  Pebble.openURL(settingsPage.pageUrl(loadSettings(), 'pebblejs://close#'));
});

// New settings: keep them and fetch the forecast again in the new units.
Pebble.addEventListener('webviewclosed', function (e) {
  if (!e || !e.response) return;
  try {
    var r = e.response, s = JSON.parse(/^[\[{]/.test(r) ? r : decodeURIComponent(r));
    localStorage.setItem(SETTINGS_KEY, JSON.stringify({ metric: !!s.metric, clock: s.clock === 1 || s.clock === 2 ? s.clock : 0 }));
  } catch (err) {
    return console.log('Raincheck: settings answer was not readable');
  }
  refresh();
});
