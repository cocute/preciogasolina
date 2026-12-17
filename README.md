# <img src="docs/icono.png" width="48" align="top"> Precio Gasolina

Las **gasolineras más baratas alrededor del coche**, para pantallas con **Windows Embedded Compact 7 (Windows CE)** como la radio del Hyundai Tucson 2015. Usa la posición del **GPS**, deja elegir **Gasolina 95 o Diésel** y el **radio de búsqueda (5, 10, 20, 30 o 50 km)**, y las ordena de la más barata a la más cara con los precios oficiales del Ministerio.

**⬇️ [Descargar la última versión](https://github.com/cocute/preciogasolina/releases/latest)**
- `PrecioGasolina-WinCE.zip`: para la radio. Copiar `PrecioGasolina.exe` y `PrecioGasolina.ini` a `\SDMemory\APPS\GASOLINA\` y ejecutar. Es nativa (C/Win32 para ARM): no necesita .NET.
- `PrecioGasolina-PC.zip`: la misma app para probarla en un PC con Windows.

![Lista con Gasolina 95](docs/lista.png) ![Lista con Diésel](docs/diesel.png)
![Detalle de una gasolinera](docs/detalle.png) ![Esperando al GPS](docs/gps.png)

*(Capturas con precios reales alrededor de Almudévar, sacados de preciosgasolina.es.)*

## Qué hace
- **Lista ordenada por precio**: medalla para las tres más baratas, logo de color de cada marca, distancia con una flecha hacia dónde queda (norte arriba) y el precio en verde (la más barata) → amarillo → rojo (la más cara), con lo que cuesta de más cada litro.
- **Ficha de cada gasolinera**: precio de los dos combustibles, brújula con la distancia, horario, cuánto cuesta llenar el depósito (62 L) y cuánto se ahorra o se paga de más.
- **GPS**: lo busca solo (GPS Intermediate Driver de Windows CE o tramas NMEA en los puertos COM1–COM9 a 4800/9600/38400/115200…). Mientras no hay señal usa la última posición o la del `.ini`. Si el coche se aleja de donde se buscó, vuelve a buscar.
- **Fuente de datos** a elegir con un botón: **Auto** (el Ministerio y, si no responde, preciosgasolina.es), **Ministerio** o **Gasolina hoy** (preciosgasolina.es).
- Se actualiza sola cada 15 minutos. Recuerda el combustible, el radio y la última posición (`ultima.txt`).

## Cómo funciona
```
Radio del coche (PrecioGasolina.exe, C / Win32 nativo para Windows CE ARM)
        │  HTTP, texto plano
        ▼
Worker de Cloudflare (worker/gasolineras.js)
        │  HTTPS, JSON
        ├──► API REST del Ministerio (solo las provincias que tocan el círculo; cada 30 min, a veces caída)
        └──► API "Gasolina hoy" api.preciosgasolina.es (mismos datos; 2 veces al día; CC BY 4.0)
```
El Windows CE no puede conectar con la mayoría de webs actuales (HTTPS moderno) y el JSON del Ministerio es muy grande para la radio. El Worker descarga los precios, se queda con las gasolineras dentro del radio, las ordena y se las pasa a la pantalla en un texto muy simple por HTTP.

Con `fuente=auto` (por defecto) prueba el Ministerio (como mucho 7 s) y, si falla, preciosgasolina.es; tras un fallo no vuelve a esperar al Ministerio en 10 minutos. Del Ministerio guarda los datos 30 minutos y, si deja de responder, usa la última copia buena (24 h). preciosgasolina.es devuelve como mucho las 50 más baratas del radio.

`GET /gasolineras?lat=42.0438&lon=-0.5836&km=10&tipo=95` (o `tipo=diesel`; opcional `&fuente=auto|ministerio|preciosgasolina`) devuelve:
```
D  tipo  km  lat  lon  fecha de los precios  nº gasolineras  hora  fuente usada
G  precio  precio del otro combustible  lat  lon  rótulo  dirección  localidad  horario  km  margen  R(socios)
```

## Puesta en marcha
1. **Worker**: en Cloudflare, *Workers & Pages → Create → Worker*, conéctalo a este repositorio (*Import a repository* → `cocute/preciogasolina`) con el nombre `preciogasolina`: se despliega solo en cada push gracias a `wrangler.jsonc`. También vale crearlo a mano y pegar `worker/gasolineras.js`. Comprueba en el navegador `https://preciogasolina.cocute.workers.dev/gasolineras?lat=42.0438&lon=-0.5836&km=10&tipo=95`. Si le pones otro nombre, cambia `servidor=` en `PrecioGasolina.ini`.
2. **App**: descarga `PrecioGasolina-WinCE.zip` de Releases y copia su contenido a la tarjeta de la radio (instrucciones en `LEEME.txt`).

## Compilar
Todo el código de la app está en `app/gasolina.c` (un solo fichero, mismo sistema que EstacionCE y Resultados CE). El icono es `app/gasolina.ico` (se genera con `python3 herramientas/icono.py`, en formato BMP porque Windows CE no lee iconos PNG) y se mete en los `.exe` con `app/gasolina.rc`.
- `.github/workflows/compilar.yml` descarga el compilador **cegcc** (arm-mingw32ce) ya hecho de la release `compilador` de `cocute/resultadosCE`, compila `PrecioGasolina.exe` (radio) y `PrecioGasolinaPC.exe` (PC), genera capturas con el mismo código de dibujo (cairo, `-DPREVIEW`) y publica una Release.

Captura en local: `gcc -DPREVIEW app/gasolina.c -o preview $(pkg-config --cflags --libs cairo) -lm && node pruebas/capturas.mjs ./preview capturas`

Probar la app de PC sin desplegar el Worker: `node pruebas/servidor.mjs 8787 --ejemplo` y `servidor=http://localhost:8787` en el `.ini`.

Datos: precios de carburantes del Ministerio para la Transición Ecológica y el Reto Demográfico (Geoportal de Gasolineras), directamente o a través de [Gasolina hoy (preciosgasolina.es)](https://preciosgasolina.es/), con licencia [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
