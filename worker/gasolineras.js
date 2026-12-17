// Worker de Cloudflare para la app "Precio Gasolina" (Windows CE de la radio del coche).
//
//   GET /gasolineras?lat=42.0438&lon=-0.5836&km=10&tipo=95        (tipo: 95 o diesel)
//       [&max=150]  [&restringidas=1]  (incluir cooperativas de venta solo a socios)
//
// Lee los precios oficiales del Ministerio (Geoportal de Gasolineras, API REST pública,
// se actualiza cada media hora), se queda con las gasolineras que están dentro del radio,
// las ordena de la más barata a la más cara y las devuelve en texto plano:
//
//   D <tab> tipo <tab> km <tab> lat <tab> lon <tab> fecha del Ministerio <tab> nº gasolineras <tab> hora
//   G <tab> precio <tab> precio del otro combustible <tab> lat <tab> lon <tab> rótulo <tab> dirección
//     <tab> localidad <tab> horario <tab> distancia km <tab> margen (D/I/N) <tab> R si es venta restringida
//   X <tab> mensaje de error
//
// Precios con punto decimal y 3 decimales ("1.459"); vacío si no lo vende.
// Se despliega solo desde GitHub (wrangler.jsonc). No necesita secretos.

const MINISTERIO = "sedeaplicaciones.minetur.gob.es/ServiciosRESTCarburantes/PreciosCarburantes/EstacionesTerrestres/";
const CACHE_MIN = 30;   // el Ministerio actualiza cada 30 minutos

// Caja (lat mín, lat máx, lon mín, lon máx) de cada provincia (código INE = IDProvincia del Ministerio).
// Sirve para descargar solo las provincias que tocan el círculo de búsqueda.
const PROVINCIAS = [
  ["01", 42.45, 43.24, -3.30, -2.22], ["02", 38.01, 39.44, -2.90, -0.90], ["03", 37.83, 38.91, -1.11, 0.25], ["04", 35.92, 37.94, -3.16, -1.61],
  ["05", 40.06, 41.18, -5.76, -4.14], ["06", 37.92, 39.47, -7.36, -4.63], ["07", 38.62, 40.11, 1.14, 4.35], ["08", 41.17, 42.34, 1.34, 2.80],
  ["09", 41.43, 43.22, -4.36, -2.50], ["10", 39.01, 40.51, -7.56, -4.93], ["11", 35.98, 37.07, -6.49, -5.07], ["12", 39.69, 40.81, -0.87, 0.71],
  ["13", 38.32, 39.60, -5.07, -2.62], ["14", 37.16, 38.75, -5.61, -3.98], ["15", 42.44, 43.81, -9.32, -7.64], ["16", 39.21, 40.68, -3.19, -1.12],
  ["17", 41.63, 42.51, 1.70, 3.35], ["18", 36.67, 38.10, -4.35, -2.19], ["19", 40.13, 41.35, -3.56, -1.52], ["20", 42.88, 43.42, -2.62, -1.71],
  ["21", 36.78, 38.22, -7.54, -6.10], ["22", 41.33, 42.94, -0.95, 0.79], ["23", 37.36, 38.55, -4.31, -2.42], ["24", 42.01, 43.26, -7.10, -4.71],
  ["25", 41.26, 42.88, 0.30, 1.88], ["26", 41.90, 42.66, -3.15, -1.66], ["27", 42.31, 43.78, -8.02, -6.79], ["28", 39.86, 41.18, -4.59, -3.04],
  ["29", 36.29, 37.30, -5.63, -3.75], ["30", 37.35, 38.78, -2.36, -0.63], ["31", 41.89, 43.33, -2.52, -0.70], ["32", 41.79, 42.60, -8.39, -6.71],
  ["33", 42.86, 43.69, -7.20, -4.49], ["34", 41.74, 43.08, -5.05, -3.87], ["35", 27.71, 29.44, -15.85, -13.31], ["36", 41.85, 42.88, -8.97, -7.84],
  ["37", 40.22, 41.31, -6.95, -5.07], ["38", 27.62, 28.88, -18.18, -16.10], ["39", 42.74, 43.53, -4.87, -3.13], ["40", 40.61, 41.61, -4.74, -3.19],
  ["41", 36.82, 38.22, -6.56, -4.63], ["42", 41.04, 42.17, -3.56, -1.76], ["43", 40.50, 41.60, 0.14, 1.66], ["44", 39.83, 41.37, -1.83, 0.31],
  ["45", 39.24, 40.33, -5.43, -2.89], ["46", 38.67, 40.23, -1.55, -0.01], ["47", 41.07, 42.33, -5.54, -3.96], ["48", 42.96, 43.48, -3.47, -2.39],
  ["49", 41.10, 42.27, -7.05, -5.21], ["50", 40.92, 42.76, -2.19, 0.41], ["51", 35.15, 35.94, -5.44, -4.28], ["52", 35.25, 35.34, -2.99, -2.90],
];

const texto = (t, status = 200, segundos = 60) => new Response(t, {
  status,
  headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": `public, max-age=${segundos}`, "Access-Control-Allow-Origin": "*" },
});
const limpia = v => String(v ?? "").replace(/[\t\r\n]+/g, " ").replace(/\s{2,}/g, " ").trim();
const linea = (...c) => c.map(limpia).join("\t");

export default {
  async fetch(req, env, ctx) {
    const url = new URL(req.url);
    const ruta = url.pathname.replace(/\/+$/, "");
    if (ruta === "/gasolineras") {
      try { return await gasolineras(url, ctx); }
      catch (e) { return texto(linea("X", "Error del servidor: " + (e && e.message || e)) + "\n", 200, 0); }
    }
    return texto("Precio Gasolina: usa /gasolineras?lat=42.04&lon=-0.58&km=10&tipo=95 (o tipo=diesel)\n");
  },
};

// ---------- utilidades ----------

const num = s => { const v = parseFloat(String(s ?? "").replace(",", ".")); return isFinite(v) ? v : NaN; };
const rad = g => g * Math.PI / 180;
function distancia(la1, lo1, la2, lo2) {   // km (haversine)
  const a = Math.sin(rad(la2 - la1) / 2) ** 2 + Math.cos(rad(la1)) * Math.cos(rad(la2)) * Math.sin(rad(lo2 - lo1) / 2) ** 2;
  return 12742 * Math.asin(Math.min(1, Math.sqrt(a)));
}
// clave sin tildes ni mayúsculas: "Rótulo" -> "rotulo"
const norm = k => k.normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase().trim();

// Provincias cuya caja está a menos de "km" del punto
function provinciasCerca(lat, lon, km) {
  const cosl = Math.cos(rad(lat));
  return PROVINCIAS.filter(([, a, b, c, d]) => {
    const dy = Math.max(0, a - lat, lat - b) * 111.2;
    const dx = Math.max(0, c - lon, lon - d) * 111.2 * cosl;
    return Math.hypot(dx, dy) <= km + 2;
  }).map(p => p[0]);
}

// Convierte una gasolinera del Ministerio en un array compacto
// [lat, lon, rótulo, dirección, localidad, horario, precio 95, precio diésel, margen, restringida]
function compacta(e) {
  const c = {};
  for (const k in e) c[norm(k)] = e[k];
  const lat = num(c["latitud"]);
  const lon = num(c["longitud (wgs84)"] ?? c["longitud"]);
  if (!isFinite(lat) || !isFinite(lon)) return null;
  let p95 = num(c["precio gasolina 95 e5"]);
  if (!(p95 > 0)) p95 = num(c["precio gasolina 95 e10"]);
  if (!(p95 > 0)) p95 = num(c["precio gasolina 95 e5 premium"]);
  let pdi = num(c["precio gasoleo a"]);
  if (!(pdi > 0)) pdi = num(c["precio gasoleo premium"]);
  if (!(p95 > 0) && !(pdi > 0)) return null;
  return [lat, lon, c["rotulo"] || "Gasolinera", c["direccion"] || "", c["localidad"] || c["municipio"] || "",
          c["horario"] || "", p95 > 0 ? p95 : 0, pdi > 0 ? pdi : 0, c["margen"] || "",
          /^r/i.test(c["tipo venta"] || "") ? 1 : 0];
}

async function bajaMinisterio(ruta) {
  let ultimo;
  for (const esquema of ["https://", "http://"]) {   // por si un día falla el certificado del Ministerio
    try {
      const r = await fetch(esquema + MINISTERIO + ruta, {
        headers: { "Accept": "application/json", "User-Agent": "Mozilla/5.0 (PrecioGasolina)" },
        cf: { cacheTtl: CACHE_MIN * 60, cacheEverything: true },
      });
      if (!r.ok) throw new Error("el Ministerio respondió " + r.status);
      return await r.json();
    } catch (e) { ultimo = e; }
  }
  throw ultimo;
}

// Gasolineras de una provincia (ya compactadas). Se guardan 24 h en la cache de Cloudflare,
// pero se renuevan cada 30 min; si el Ministerio no responde se usa la última copia buena.
const memoria = new Map();
async function provincia(id, ctx) {
  const m = memoria.get(id);
  if (m && Date.now() - m.t < CACHE_MIN * 60e3) return m.d;
  const cache = typeof caches !== "undefined" ? caches.default : null;
  const clave = new Request("https://cache.preciogasolina/provincia/" + id);
  let guardado = m || null;
  if (!guardado && cache) {
    const r = await cache.match(clave);
    if (r) guardado = await r.json();
    if (guardado && Date.now() - guardado.t < CACHE_MIN * 60e3) { memoria.set(id, guardado); return guardado.d; }
  }
  let j;
  try { j = await bajaMinisterio("FiltroProvincia/" + id); }
  catch (e) { if (guardado) return guardado.d; throw e; }
  const lista = j.ListaEESSPrecio || j.listaEESSPrecio || [];
  const d = { fecha: j.Fecha || "", e: lista.map(compacta).filter(Boolean) };
  if (!d.e.length && guardado) return guardado.d;
  const nuevo = { t: Date.now(), d };
  memoria.set(id, nuevo);
  if (cache) {
    const p = cache.put(clave, new Response(JSON.stringify(nuevo), { headers: { "Cache-Control": "public, max-age=86400" } }));
    if (ctx && ctx.waitUntil) ctx.waitUntil(p); else await p;
  }
  return d;
}

const precio = v => v > 0 ? v.toFixed(3) : "";

// ---------- /gasolineras ----------

async function gasolineras(url, ctx) {
  const q = url.searchParams;
  const lat = num(q.get("lat")), lon = num(q.get("lon"));
  const km = Math.min(100, Math.max(1, num(q.get("km")) || 10));
  const diesel = /^(d|gasoleo|gasoil)/i.test(q.get("tipo") || "");   // "diesel", "gasoleo", "gasoil"
  const max = Math.min(300, Math.max(10, num(q.get("max")) || 150));
  const todas = q.get("restringidas") === "1";
  if (!isFinite(lat) || !isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180)
    return texto(linea("X", "Faltan las coordenadas (lat y lon)") + "\n", 200, 0);

  const ids = provinciasCerca(lat, lon, km);
  if (!ids.length) return texto(linea("X", "Esa posición está fuera de España") + "\n", 200, 300);

  const datos = await Promise.allSettled(ids.map(id => provincia(id, ctx)));
  const ok = datos.filter(d => d.status === "fulfilled").map(d => d.value);
  if (!ok.length) {
    const e = datos.find(d => d.status === "rejected");
    return texto(linea("X", "No responde el servidor del Ministerio (" + (e && e.reason && e.reason.message || "error") + ")") + "\n", 200, 0);
  }

  const lista = [];
  for (const prov of ok) for (const e of prov.e) {
    const p = diesel ? e[7] : e[6];
    if (!(p > 0) || (e[9] && !todas)) continue;
    const d = distancia(lat, lon, e[0], e[1]);
    if (d <= km) lista.push([p, d, e]);
  }
  lista.sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  const fecha = ok.map(p => p.fecha).filter(Boolean).sort().pop() || "";
  const hora = new Intl.DateTimeFormat("es-ES", { timeZone: "Europe/Madrid", hour: "2-digit", minute: "2-digit", hour12: false }).format(new Date());

  const out = [linea("D", diesel ? "diesel" : "95", km, lat.toFixed(5), lon.toFixed(5), fecha, lista.length, hora)];
  for (const [p, d, e] of lista.slice(0, max))
    out.push(linea("G", precio(p), precio(diesel ? e[6] : e[7]), e[0].toFixed(5), e[1].toFixed(5),
                   e[2], e[3], e[4], e[5], d.toFixed(2), e[8], e[9] ? "R" : ""));
  return texto(out.join("\n") + "\n", 200, 120);
}
