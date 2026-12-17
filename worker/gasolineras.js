// Worker de Cloudflare para la app "Precio Gasolina" (Windows CE de la radio del coche).
//
//   GET /gasolineras?lat=42.0438&lon=-0.5836&km=10&tipo=95        (tipo: 95 o diesel)
//       [&fuente=auto|ministerio|preciosgasolina]  [&max=150]
//       [&restringidas=1]  (incluir cooperativas de venta solo a socios; solo con el Ministerio)
//
// Fuentes de datos:
//   - ministerio: API REST oficial del Ministerio (Geoportal de Gasolineras), se actualiza
//     cada media hora pero a veces está caída (HTTP 503).
//   - preciosgasolina: API "Gasolina hoy" (api.preciosgasolina.es), gratuita y sin registro,
//     con los mismos datos del Ministerio; se actualiza dos veces al día. Licencia CC BY 4.0.
//     Como mucho da las 50 más baratas del radio (radio máximo 50 km).
//   - auto (por defecto): el Ministerio y, si no responde, preciosgasolina.
//
// Se queda con las gasolineras que están dentro del radio, las ordena de la más barata
// a la más cara y las devuelve en texto plano:
//
//   D <tab> tipo <tab> km <tab> lat <tab> lon <tab> fecha de los precios <tab> nº gasolineras <tab> hora
//     <tab> fuente usada ("Ministerio" o "preciosgasolina.es")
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

// fetch con tiempo máximo
async function bajar(url, ms, opciones = {}) {
  const ctl = new AbortController();
  const t = setTimeout(() => ctl.abort(), ms);
  try { return await fetch(url, { ...opciones, signal: ctl.signal }); }
  catch (e) { throw new Error(e && e.name === "AbortError" ? "no contesta" : (e && e.message || String(e))); }
  finally { clearTimeout(t); }
}

async function bajaMinisterio(ruta, rapido) {
  let ultimo;
  // por si un día falla el certificado del Ministerio se prueba también http (salvo en modo rápido)
  for (const esquema of rapido ? ["https://"] : ["https://", "http://"]) {
    try {
      const r = await bajar(esquema + MINISTERIO + ruta, rapido ? 7000 : 20000, {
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
async function provincia(id, ctx, rapido) {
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
  try { j = await bajaMinisterio("FiltroProvincia/" + id, rapido); }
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

// ---------- fuente preciosgasolina.es ----------

const PG = "https://api.preciosgasolina.es/v1/stations/nearby";
let caidaMinisterio = 0;   // si el Ministerio acaba de fallar, en modo auto no se espera por él un rato

async function pgCerca(lat, lon, km, fuel) {
  const url = `${PG}?lat=${lat.toFixed(4)}&lng=${lon.toFixed(4)}&radius_km=${Math.min(50, km)}&fuel=${fuel}&sort=price&limit=50`;
  const r = await bajar(url, 12000, {
    headers: { "Accept": "application/json", "User-Agent": "PrecioGasolina (radio Windows CE)" },
    cf: { cacheTtl: 1800, cacheEverything: true },
  });
  if (!r.ok) {
    let d = "";
    try { d = (await r.json()).detail || ""; } catch (e) { /* nada */ }
    throw new Error("preciosgasolina.es respondió " + r.status + (d ? " (" + d + ")" : ""));
  }
  const j = await r.json();
  if (!j || !j.data || !Array.isArray(j.data.stations)) throw new Error("respuesta rara de preciosgasolina.es");
  return j;
}

const fechaMadrid = iso => {
  const d = new Date(iso);
  if (isNaN(d)) return "";
  const p = {};
  for (const x of new Intl.DateTimeFormat("es-ES", { timeZone: "Europe/Madrid", day: "2-digit", month: "2-digit", year: "numeric",
    hour: "2-digit", minute: "2-digit", hour12: false }).formatToParts(d)) p[x.type] = x.value;
  return `${p.day}/${p.month}/${p.year} ${p.hour}:${p.minute}`;
};

async function desdePreciosGasolina(lat, lon, km, diesel) {
  const [uno, otro] = await Promise.allSettled([
    pgCerca(lat, lon, km, diesel ? "diesel" : "gasoline_95"),
    pgCerca(lat, lon, km, diesel ? "gasoline_95" : "diesel"),
  ]);
  if (uno.status === "rejected") throw uno.reason;
  const otros = new Map();
  if (otro.status === "fulfilled") for (const e of otro.value.data.stations) otros.set(e.id, e.price);
  const lista = uno.value.data.stations.filter(e => e.price > 0 && isFinite(e.lat) && isFinite(e.lng));
  const meta = uno.value.meta || {};
  return {
    fecha: fechaMadrid(meta.last_updated),
    total: lista.length,
    filas: lista.map(e => [e.price, otros.get(e.id) || 0, e.lat, e.lng, e.name || (e.brand && e.brand.name) || "Gasolinera",
      e.address || "", (e.municipality && e.municipality.name) || "", e.hours || "", e.distance_km, "", 0]),
  };
}

// ---------- fuente Ministerio ----------

async function desdeMinisterio(lat, lon, km, diesel, todas, ctx, rapido) {
  const ids = provinciasCerca(lat, lon, km);
  if (!ids.length) throw new Error("Esa posición está fuera de España");
  const datos = await Promise.allSettled(ids.map(id => provincia(id, ctx, rapido)));
  const ok = datos.filter(d => d.status === "fulfilled").map(d => d.value);
  if (!ok.length) {
    const e = datos.find(d => d.status === "rejected");
    throw new Error("No responde el servidor del Ministerio (" + (e && e.reason && e.reason.message || "error") + ")");
  }
  const lista = [];
  for (const prov of ok) for (const e of prov.e) {
    const p = diesel ? e[7] : e[6];
    if (!(p > 0) || (e[9] && !todas)) continue;
    const d = distancia(lat, lon, e[0], e[1]);
    if (d <= km) lista.push([p, d, e]);
  }
  lista.sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  return {
    fecha: ok.map(p => p.fecha).filter(Boolean).sort().pop() || "",
    total: lista.length,
    filas: lista.map(([p, d, e]) => [p, diesel ? e[6] : e[7], e[0], e[1], e[2], e[3], e[4], e[5], d, e[8], e[9]]),
  };
}

// ---------- /gasolineras ----------

async function gasolineras(url, ctx) {
  const q = url.searchParams;
  const lat = num(q.get("lat")), lon = num(q.get("lon"));
  const km = Math.min(100, Math.max(1, num(q.get("km")) || 10));
  const diesel = /^(d|gasoleo|gasoil)/i.test(q.get("tipo") || "");   // "diesel", "gasoleo", "gasoil"
  const max = Math.min(300, Math.max(10, num(q.get("max")) || 150));
  const todas = q.get("restringidas") === "1";
  const fuente = /^p|^g/i.test(q.get("fuente") || "") ? "pg" : /^m/i.test(q.get("fuente") || "") ? "min" : "auto";
  if (!isFinite(lat) || !isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180)
    return texto(linea("X", "Faltan las coordenadas (lat y lon)") + "\n", 200, 0);
  if (!provinciasCerca(lat, lon, km).length) return texto(linea("X", "Esa posición está fuera de España") + "\n", 200, 300);

  let r = null, usada = "", errores = [];
  if (fuente !== "pg" && !(fuente === "auto" && Date.now() - caidaMinisterio < 10 * 60e3)) {
    try { r = await desdeMinisterio(lat, lon, km, diesel, todas, ctx, fuente === "auto"); usada = "Ministerio"; }
    catch (e) { errores.push(e.message || String(e)); if (fuente === "auto") caidaMinisterio = Date.now(); }
  }
  if (!r && fuente !== "min") {
    try { r = await desdePreciosGasolina(lat, lon, km, diesel); usada = "preciosgasolina.es"; }
    catch (e) { errores.push(e.message || String(e)); }
  }
  if (!r) return texto(linea("X", errores.join(" / ") || "No hay datos") + "\n", 200, 0);

  const hora = new Intl.DateTimeFormat("es-ES", { timeZone: "Europe/Madrid", hour: "2-digit", minute: "2-digit", hour12: false }).format(new Date());
  const out = [linea("D", diesel ? "diesel" : "95", km, lat.toFixed(5), lon.toFixed(5), r.fecha, r.total, hora, usada)];
  for (const [p, otro, la, lo, rot, dir, loc, hor, d, margen, restr] of r.filas.slice(0, max))
    out.push(linea("G", precio(p), precio(otro), (+la).toFixed(5), (+lo).toFixed(5), rot, dir, loc, hor, (+d).toFixed(2), margen, restr ? "R" : ""));
  return texto(out.join("\n") + "\n", 200, 120);
}
