// Servidor local que ejecuta worker/gasolineras.js en Node (para probar la app sin desplegar el Worker).
//   node pruebas/servidor.mjs [puerto] [--ejemplo]
// Con --ejemplo no consulta al Ministerio: usa pruebas/datos/ministerio-ejemplo.json.
// En PrecioGasolina.ini pon: servidor=http://localhost:8787
import http from "node:http";
import fs from "node:fs";
import worker from "../worker/gasolineras.js";

const puerto = +process.argv.find(a => /^\d+$/.test(a)) || 8787;
if (process.argv.includes("--ejemplo")) {
  const ejemplo = JSON.parse(fs.readFileSync(new URL("./datos/ministerio-ejemplo.json", import.meta.url)));
  globalThis.fetch = async url => {
    const m = String(url).match(/FiltroProvincia\/(\d+)/);
    const lista = m ? ejemplo.ListaEESSPrecio.filter(e => e.IDProvincia === m[1]) : [];
    return new Response(JSON.stringify({ ...ejemplo, ListaEESSPrecio: lista }), { headers: { "Content-Type": "application/json" } });
  };
}
http.createServer(async (req, res) => {
  try {
    console.log(req.url);
    const r = await worker.fetch(new Request("http://localhost" + req.url), {}, {});
    res.writeHead(r.status, Object.fromEntries(r.headers));
    res.end(Buffer.from(await r.arrayBuffer()));
  } catch (e) { res.writeHead(500); res.end(String(e)); }
}).listen(puerto, () => console.log("Escuchando en http://localhost:" + puerto));
