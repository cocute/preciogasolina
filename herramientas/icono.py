"""Genera app/gasolina.ico: surtidor de gasolina con una moneda de euro.
Iconos en formato BMP de 32 bits (Windows CE no entiende iconos PNG).
Uso: python3 herramientas/icono.py"""
import struct
from PIL import Image, ImageDraw, ImageFont

G = 1024  # se dibuja grande y se reduce


def dibuja(con_euro):
    im = Image.new("RGBA", (G, G), (0, 0, 0, 0))
    m = 24
    # fondo: degradado verde con esquinas redondeadas
    fondo = Image.new("RGBA", (G, G))
    df = ImageDraw.Draw(fondo)
    for y in range(G):
        t = y / G
        df.line([(0, y), (G, y)], fill=(int(46 + (16 - 46) * t), int(204 + (130 - 204) * t), int(113 + (95 - 113) * t), 255))
    mask = Image.new("L", (G, G), 0)
    ImageDraw.Draw(mask).rounded_rectangle([m, m, G - m, G - m], radius=210, fill=255)
    im.paste(fondo, (0, 0), mask)
    d = ImageDraw.Draw(im)
    # brillo arriba
    brillo = Image.new("RGBA", (G, G), (0, 0, 0, 0))
    ImageDraw.Draw(brillo).ellipse([-200, -700, G + 200, 380], fill=(255, 255, 255, 38))
    im.alpha_composite(Image.composite(brillo, Image.new("RGBA", (G, G), (0, 0, 0, 0)), mask))
    d = ImageDraw.Draw(im)

    b = (255, 255, 255)
    s = 0.86 if con_euro else 1.0
    ox, oy = (120, 150) if con_euro else (175, 150)

    def R(x1, y1, x2, y2, r, fill):
        d.rounded_rectangle([ox + x1 * s, oy + y1 * s, ox + x2 * s, oy + y2 * s], radius=r * s, fill=fill)

    def L(pts, w):
        p = [(ox + x * s, oy + y * s) for x, y in pts]
        d.line(p, fill=b, width=int(w * s), joint="curve")
        for x, y in p:
            r = w * s / 2
            d.ellipse([x - r, y - r, x + r, y + r], fill=b)

    # sombra
    sombra = Image.new("RGBA", (G, G), (0, 0, 0, 0))
    ImageDraw.Draw(sombra).rounded_rectangle([ox + 30 * s, oy + 40 * s, ox + 470 * s, oy + 760 * s], radius=60 * s, fill=(0, 60, 30, 70))
    im.alpha_composite(sombra)
    d = ImageDraw.Draw(im)
    R(0, 0, 440, 700, 60, b)                    # cuerpo del surtidor
    R(60, 70, 380, 290, 30, (30, 150, 90))      # pantalla
    R(-40, 660, 480, 740, 25, b)                # base
    # manguera y boquerel
    L([(440, 230), (560, 300), (560, 560), (640, 560), (640, 200)], 52)
    R(590, 90, 700, 230, 25, b)
    if con_euro:  # moneda de euro abajo a la derecha
        cx, cy, r = 735, 735, 205
        d.ellipse([cx - r - 14, cy - r - 4, cx + r + 14, cy + r + 24], fill=(0, 70, 30, 110))
        d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=(214, 150, 30))
        d.ellipse([cx - r * 0.84, cy - r * 0.84, cx + r * 0.84, cy + r * 0.84], fill=(250, 205, 70))
        try:
            f = ImageFont.truetype("DejaVuSans-Bold.ttf", 260)
        except OSError:
            f = ImageFont.load_default()
        t = "€"
        bb = d.textbbox((0, 0), t, font=f)
        d.text((cx - (bb[2] - bb[0]) / 2 - bb[0], cy - (bb[3] - bb[1]) / 2 - bb[1]), t, font=f, fill=(150, 95, 10))
    return im


def bmp_entry(im):
    s = im.size[0]
    px = im.load()
    xor = bytearray()
    for y in range(s - 1, -1, -1):
        for x in range(s):
            r, g, b, a = px[x, y]
            xor += bytes((b, g, r, a))
    fila = ((s + 31) // 32) * 4
    andm = bytearray()
    for y in range(s - 1, -1, -1):
        bits = bytearray(fila)
        for x in range(s):
            if px[x, y][3] < 128:
                bits[x // 8] |= 0x80 >> (x % 8)
        andm += bits
    cab = struct.pack("<IiiHHIIiiII", 40, s, s * 2, 1, 32, 0, len(xor) + len(andm), 0, 0, 0, 0)
    return cab + bytes(xor) + bytes(andm)


grande, pequeno = dibuja(True), dibuja(False)
tam = [16, 24, 32, 48, 64, 128]
datos = [bmp_entry((grande if s >= 48 else pequeno).resize((s, s), Image.LANCZOS)) for s in tam]
out = struct.pack("<HHH", 0, 1, len(tam))
off = 6 + 16 * len(tam)
for s, b in zip(tam, datos):
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(b), off)
    off += len(b)
out += b"".join(datos)
open("app/gasolina.ico", "wb").write(out)
import os
os.makedirs("docs", exist_ok=True)
grande.resize((256, 256), Image.LANCZOS).save("docs/icono.png")
print("app/gasolina.ico", len(out), "bytes")
