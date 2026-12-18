// Dev-only stand-in for chrome://resources/js/load_time_data.js.
const data = window.__KHOJ_STRINGS__ || {};
export const loadTimeData = {
  getString(id) {
    if (!(id in data)) throw new Error(`Missing string: ${id}`);
    return String(data[id]);
  },
  valueExists(id) { return id in data; },
};
