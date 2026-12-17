# Precio Gasolina — contexto del proyecto

**Responde siempre en español** (explicaciones, resúmenes, todo). El usuario no es programador profesional: explica claro y sin jerga.

## Qué es
App nativa Win32 en C (`app/gasolina.c`, un solo fichero) que busca las gasolineras más baratas alrededor del coche (GPS), con Gasolina 95 o Diésel y radio de 5/10/20/30/50 km, para la radio del coche del usuario: **Windows Embedded Compact 7**, Freescale i.MX (ARM), pantalla de unos 800x480 (Hyundai Tucson 2015).
- La radio **no tiene .NET**: solo C nativo compilado con cegcc (arm-mingw32ce), igual que `cocute/estacion-ce` y `cocute/resultadosCE`.
- Se copia en `\SDMemory\APPS\GASOLINA\` (`PrecioGasolina.exe` + `PrecioGasolina.ini`). Guarda su estado en `ultima.txt`.

## Datos
- `worker/gasolineras.js`: Cloudflare Worker `preciogasolina.cocute.workers.dev` (se despliega solo desde GitHub con `wrangler.jsonc`). Lee la API REST del Ministerio (`sedeaplicaciones.minetur.gob.es/ServiciosRESTCarburantes/.../EstacionesTerrestres/FiltroProvincia/NN`), solo las provincias cuya caja toca el círculo, filtra por distancia, ordena por precio y devuelve texto plano (tabuladores). Cache 30 min y copia de seguridad 24 h por si el Ministerio falla.
- Desde fuera de España (sesiones de Claude, GitHub Actions) la API del Ministerio puede dar 503: las capturas usan entonces `pruebas/datos/ministerio-ejemplo.json` (datos inventados).
- La app prueba `http://` y, si falla, `https://` (WinCE tiene TLS antiguo).

## GPS
- Primero el GPS Intermediate Driver (`gpsapi.dll`, cargada con LoadLibrary; `GPS_POSITION` leído por desplazamientos: lat 32, lon 40, válidos 8, satélites 96).
- Si no, busca NMEA ($GxRMC/$GxGGA con checksum) en COM1..COM9 (CE) o COM1..COM20 (PC) a 4800/9600/38400/115200/19200/57600. `gps=COM2:4800` o `gps=no` en el `.ini`.
- Sin GPS: última posición (`ultima.txt`) o `posicion=` del `.ini`.

## Código
- Capa de dibujo propia con GDI (solo primitivas que existen en CE) y cairo (`-DPREVIEW`, capturas PNG en Linux con el mismo código).
- Icono: `app/gasolina.ico` (BMP 32 bits) generado con `herramientas/icono.py`, enlazado con windres y `app/gasolina.rc`.
- Iconos de la interfaz dibujados por código. Nada de `swprintf`. Ojo con `\x00ED` seguido de letra hexadecimal: partir la cadena (`L"se\x00F1" L"al"`).

## Compilación (GitHub Actions)
- `compilar.yml`: descarga `cegcc-arm.tar.gz` de la release `compilador` de `cocute/resultadosCE` (cache), compila `PrecioGasolina.exe` y `PrecioGasolinaPC.exe`, hace capturas y publica una release `v1.0.N`.
