export function roadDetails(properties) {
  const name = properties['name:zh'] || properties.name;
  const result = typeof name === 'string' && name ? { name } : {};
  for (const direction of ['forward', 'backward']) {
    const oneWay = direction === 'forward'
      ? ['yes', '1', 'true'].includes(String(properties.oneway))
      : String(properties.oneway) === '-1';
    const turns = properties[`turn:lanes:${direction}`] ?? (oneWay ? properties['turn:lanes'] : undefined);
    const count = Number(properties[`lanes:${direction}`] ?? (oneWay ? properties.lanes : undefined));
    const entries = typeof turns === 'string' ? turns.split('|') : [];
    const key = `${direction}_lanes`;
    if (entries.length && entries.length <= 8 && (!count || count === entries.length)) {
      result[key] = entries.map(entry => entry.split(';').reduce((mask, turn) =>
        mask | ({ left: 1, through: 2, right: 4 }[turn.trim()] || 0), 0)).join('');
    } else if (Number.isInteger(count) && count > 0 && count <= 8) {
      result[key] = '0'.repeat(count);
    }
  }
  return result;
}
