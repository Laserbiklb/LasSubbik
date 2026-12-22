// Посредник для отчётов: Cloudflare Workers, бесплатный тариф.
// Принимает готовую отправку от LasSubbik 2 и пересылает боту. Тело не читает: на запрос дают 10 мс процессора.
// Ключ бота и чат — только здесь, в секретах Cloudflare: BOT_KEY и CHAT_ID. В коде и программе их нет.
const MAX = 50 * 1024 * 1024;     // предел Telegram для файла от бота
const PER_MINUTE = 5;             // отчётов в минуту с одного адреса
const seen = new Map();

function tooOften(ip, now) {
  if (seen.size > 5000) seen.clear();
  const times = (seen.get(ip) || []).filter((t) => now - t < 60000);
  times.push(now);
  seen.set(ip, times);
  return times.length > PER_MINUTE;
}

export default {
  async fetch(request, env) {
    const no = (code, why) => new Response(why, { status: code });
    if (request.method !== 'POST' || new URL(request.url).pathname !== '/report') return no(404, 'not found');
    const type = request.headers.get('content-type') || '';
    if (request.headers.get('x-lassubbik-report') !== '1' || !type.startsWith('multipart/form-data; boundary=LasSubbik2-')) return no(400, 'bad format');
    const size = Number(request.headers.get('content-length'));
    if (!size) return no(411, 'length required');
    if (size > MAX) return no(413, 'too large');
    const ip = request.headers.get('cf-connecting-ip') || '';
    // Точный счётчик Cloudflare, если он подключён; свой считает только внутри одного сервера
    if (env.LIMIT ? !(await env.LIMIT.limit({ key: ip })).success : tooOften(ip, Date.now())) return no(429, 'too often');
    const to = `https://api.telegram.org/bot${env.BOT_KEY}/sendDocument?chat_id=${encodeURIComponent(env.CHAT_ID)}`;
    try {
      const r = await fetch(to, { method: 'POST', headers: { 'content-type': type, 'content-length': String(size) }, body: request.body, duplex: 'half' });
      // Ответ Telegram наружу не отдаём: в нём имя бота и чат
      return r.ok ? new Response('ok') : no(r.status === 413 ? 413 : 502, 'telegram refused');
    } catch {
      return no(502, 'telegram unreachable');
    }
  },
};
