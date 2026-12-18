// Dev-only stand-in for chrome://resources/js/load_time_data.js (same API subset).
let data = {};
export const loadTimeData = {
  set data(value) { data = value; },
  getString(id) {
    if (!(id in data)) throw new Error(`Missing string: ${id}`);
    return String(data[id]);
  },
  valueExists(id) { return id in data; },
};
