export const FloorRole = Object.freeze({ Interior: 0, Underground: 1, Entrance: 2, Roof: 3 });

export function floorLabel({ number }) {
  return String(number).replace('-', '−');
}
