# Genera la cabecera con la clave de api5020.dll a partir de los secretos de GitHub
# (API5020_CLAVE y API5020_INDICE). La clave no está en el repositorio: solo en los
# secretos, y dentro del .exe va mezclada (XOR) para que no se lea a simple vista.
import os, sys, random
clave = os.environ.get("K", "").strip()
indice = os.environ.get("I", "").strip()
if not clave or not indice.lstrip("-").isdigit():
    print("Sin secretos API5020_CLAVE / API5020_INDICE: se usa la clave del manual")
    sys.exit(1)
sem = random.SystemRandom().randrange(1, 255)
x = [(ord(c) ^ ((sem + 37 * i) & 0xFF)) for i, c in enumerate(clave)]
with open(sys.argv[1], "w") as f:
    f.write("#define CLAVE_SEM %d\n#define CLAVE_INDICE %s\n" % (sem, indice))
    f.write("static const unsigned char CLAVE_X[] = { %s };\n" % ", ".join(map(str, x)))
print("Clave de la radio: %d caracteres, indice desde el secreto" % len(clave))
