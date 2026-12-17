# Precio Gasolina — contexto del proyecto

**Responde siempre en español** (explicaciones, resúmenes, todo). El usuario no es programador profesional: explica claro y sin jerga.

## Qué es
App nativa Win32 en C (`app/gasolina.c`, un solo fichero) que busca las gasolineras más baratas alrededor del coche (GPS), con Gasolina 95 o Diésel y radio de 5/10/20/30/50 km, para la radio del coche del usuario: **Windows Embedded Compact 7**, Freescale i.MX (ARM), pantalla de unos 800x480 (Hyundai Tucson 2015).
- La radio **no tiene .NET**: solo C nativo compilado con cegcc (arm-mingw32ce), igual que `cocute/estacion-ce` y `cocute/resultadosCE`.
- Se copia en `\SDMemory\APPS\GASOLINA\` (`PrecioGasolina.exe` + `PrecioGasolina.ini`). Guarda su estado en `ultima.txt`.

## Datos
- `worker/gasolineras.js`: Cloudflare Worker `preciogasolina.cocute.workers.dev` (se despliega solo desde GitHub con `wrangler.jsonc`). Lee la API REST del Ministerio (`sedeaplicaciones.minetur.gob.es/ServiciosRESTCarburantes/.../EstacionesTerrestres/FiltroProvincia/NN`), solo las provincias cuya caja toca el círculo, filtra por distancia, ordena por precio y devuelve texto plano (tabuladores). Cache 30 min y copia de seguridad 24 h por si el Ministerio falla.
- Segunda fuente: `api.preciosgasolina.es/v1/stations/nearby` ("Gasolina hoy", gratis, sin registro, CC BY 4.0, hay que citarla): mismos datos del Ministerio, 2 actualizaciones al día, `limit` ≤ 50, radio ≤ 50 km, 120 peticiones/min por IP. Se piden los dos combustibles y se cruzan por `id`.
- Parámetro `fuente=auto|ministerio|preciosgasolina` (botón "Fuente" en la app, `fuente=` en el `.ini`, se guarda en `ultima.txt`). El campo 8 de la línea D dice la fuente usada.
- El 17/12/2026 el servicio REST del Ministerio estuvo todo el día en 503 para todo el mundo (por eso se añadió preciosgasolina.es).
- Si ninguna fuente responde, las capturas usan `pruebas/datos/ministerio-ejemplo.json` (datos inventados).
- En las sesiones de Claude, Node necesita `NODE_USE_ENV_PROXY=1` para salir por el proxy.
- La app prueba `http://` y, si falla, `https://` (WinCE tiene TLS antiguo).

## GPS
- Primero `api5020.dll` (librería JKD de la radio LG LAN5020): LoadLibrary + tabla de exportaciones del PE (nombres C++ decorados), `API_Register(clave, índice)` (la clave real va en los secretos de GitHub `API5020_CLAVE`/`API5020_INDICE`; `herramientas/clave.py` genera `clave_radio.h` con la clave mezclada por XOR y se compila con `-DCLAVE_RADIO`; sin secretos, la del manual; el .ini puede cambiarla con `api5020_clave`/`api5020_indice`; nunca poner la clave real en el repositorio ni en el registro), `Navi_EnableGPS` y `Navi_GetLocation(double*,double*)` cada segundo. Registro en `PrecioGasolina-api5020.txt`. Si hay `api5020_gasolina.dll` junto al exe, se carga esa.
- Luego el GPS Intermediate Driver (`gpsapi.dll`, cargada con LoadLibrary; `GPS_POSITION` leído por desplazamientos: lat 32, lon 40, válidos 8, satélites 96).
- Si no, busca NMEA ($GxRMC/$GxGGA con checksum) en COM1..COM9 (CE) o COM1..COM20 (PC) a 4800/9600/38400/115200/19200/57600. `gps=COM2:4800` o `gps=no` en el `.ini`.
- Sin GPS: última posición (`ultima.txt`) o `posicion=` del `.ini`.

## Código
- Capa de dibujo propia con GDI (solo primitivas que existen en CE) y cairo (`-DPREVIEW`, capturas PNG en Linux con el mismo código).
- Icono: `app/gasolina.ico` (BMP 32 bits) generado con `herramientas/icono.py`, enlazado con windres y `app/gasolina.rc`.
- Iconos de la interfaz dibujados por código. Nada de `swprintf`. Ojo con `\x00ED` seguido de letra hexadecimal: partir la cadena (`L"se\x00F1" L"al"`).

## Compilación (GitHub Actions)
- `compilar.yml`: descarga `cegcc-arm.tar.gz` de la release `compilador` de `cocute/resultadosCE` (cache), compila `PrecioGasolina.exe` y `PrecioGasolinaPC.exe`, hace capturas y publica una release `v1.0.N`.
