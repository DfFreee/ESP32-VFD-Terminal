// GP1247AI Studio — Zero-dependency script card plugin demo
// Usage: node countdown_demo.mjs [YYYY-MM-DD]
// Outputs one JSON line: { title, badge, value, sub }

const argDate = process.argv[2];
const now = new Date();
const today = new Date(now.getFullYear(), now.getMonth(), now.getDate());

let target;
let title = `${now.getFullYear() + 1} 新年`;
if (argDate && /^\d{4}-\d{2}-\d{2}$/.test(argDate)) {
  const [y, m, d] = argDate.split('-').map(Number);
  target = new Date(y, m - 1, d);
  title = '目标倒数';
} else {
  target = new Date(now.getFullYear() + 1, 0, 1);
}

const diffDays = Math.round((target.getTime() - today.getTime()) / 86400000);
const value =
  diffDays > 0 ? `${diffDays} 天` : diffDays === 0 ? '就是今天' : `已过 ${-diffDays} 天`;
const yStr = target.getFullYear();
const mStr = String(target.getMonth() + 1).padStart(2, '0');
const dStr = String(target.getDate()).padStart(2, '0');

console.log(
  JSON.stringify({
    title,
    badge: 'DAY',
    value,
    sub: `${yStr}-${mStr}-${dStr}`,
  }),
);
