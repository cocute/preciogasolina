// Genera capturas de la app con el programa "preview" (mismo código de dibujo que la radio).
// Pide los datos a worker/gasolineras.js ejecutado aquí mismo con Node: primero con los
// precios reales (Ministerio o, si está caído, preciosgasolina.es) y, si nada responde,
// con pruebas/datos/ministerio-ejemplo.json (datos inventados).
//   node pruebas/capturas.mjs RUTA_PREVIEW CARPETA_SALIDA [--ejemplo]
import { execFileSync } from "node:child_process";
import fs from "node:fs";
import worker from "../worker/gasolineras.js";

const [preview, salida, opcion] = process.argv.slice(2);
fs.mkdirSync(salida, { recursive: true });
const tmp = fs.mkdtempSync("/tmp/gasolina-");
const LAT = 42.0438, LON = -0.5836;   // Almudévar (Huesca)

const pedir = async ruta => (await worker.fetch(new Request("http://x" + ruta), {}, {})).text();
const captura = (nombre, ...args) => {
  execFileSync(preview, ["800", "480", `${salida}/${nombre}.png`, ...args.map(String)], { stdio: "inherit" });
  console.log("captura", nombre);
};

// ¿Responde el Ministerio?
let real = false, fuenteReal = "";
if (opcion !== "--ejemplo") {
  const t = await pedir(`/gasolineras?lat=${LAT}&lon=${LON}&km=20&tipo=95`);
  real = t.startsWith("D\t") && t.split("\n").length > 2;
  fuenteReal = real ? t.split("\n")[0].split("\t")[8] : "";
  if (!real) console.log("El Ministerio no responde desde aquí:", t.trim());
}
if (!real) {
  const ejemplo = JSON.parse(fs.readFileSync(new URL("./datos/ministerio-ejemplo.json", import.meta.url)));
  const fetchReal = globalThis.fetch;
  globalThis.fetch = async (url, op) => {
    const m = String(url).match(/FiltroProvincia\/(\d+)/);
    if (!m) return fetchReal(url, op);
    const lista = ejemplo.ListaEESSPrecio.filter(e => e.IDProvincia === m[1]);
    return new Response(JSON.stringify({ ...ejemplo, ListaEESSPrecio: lista }), { headers: { "Content-Type": "application/json" } });
  };
  console.log("*** Capturas con DATOS DE EJEMPLO (pruebas/datos/ministerio-ejemplo.json) ***");
}

const datos = async (nombre, km, tipo) => {
  const t = await pedir(`/gasolineras?lat=${LAT}&lon=${LON}&km=${km}&tipo=${tipo}${real ? "" : "&fuente=ministerio"}`);
  const f = `${tmp}/${nombre}.txt`;
  fs.writeFileSync(f, t);
  console.log(`===== ${nombre}\n${t}`);
  return f;
};

const g20 = await datos("g95-20km", 20, "95");
const d10 = await datos("diesel-10km", 10, "diesel");
const d30 = await datos("diesel-30km", 30, "diesel");
const g5 = await datos("g95-5km", 5, "95");

captura("1-gasolina95-20km", "lista", g20);
captura("2-diesel-10km", "lista", d10);
captura("3-diesel-30km-bajando", "lista", d30, 300);
captura("4-detalle-la-mas-barata", "detalle", g20, 0);
captura("5-detalle", "detalle", d30, 4);
captura("6-radio-5km", "lista", g5);
captura("7-esperando-gps", "gps");
captura("8-sin-conexion", "error");
fs.writeFileSync(`${salida}/LEEME-capturas.txt`, real
  ? `Capturas hechas con precios reales (fuente: ${fuenteReal}).\n`
  : "Capturas hechas con DATOS DE EJEMPLO (inventados): desde GitHub no se pudo conectar con el Ministerio.\n");
