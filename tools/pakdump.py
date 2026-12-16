"""Extrai os scripts Lua do game.pak (so leitura). Uso: python tools/pakdump.py <game.pak> <pasta-saida>

Formato (observado): sequencia de blocos [0x01][u32 tamanho comprimido][u32 tamanho descomprimido][zlib].
Nao ha nomes de arquivo nos blocos; os scripts saem numerados pelo indice do bloco. Nao versionar a saida.
"""
import os, struct, sys, zlib

def main(pak, out):
    d = open(pak, 'rb').read()
    os.makedirs(out, exist_ok=True)
    pos = i = n = 0
    while pos + 9 <= len(d) and d[pos] == 1:
        cs, _ = struct.unpack('<II', d[pos + 1:pos + 9])
        b = zlib.decompress(d[pos + 9:pos + 9 + cs])
        pos += 9 + cs
        if len(b) > 20 and all(32 <= c < 127 or c in (9, 10, 13) for c in b[:64]) and (b'function' in b[:4000] or b'--' in b[:50]):
            open(os.path.join(out, f'{i:04d}.lua'), 'wb').write(b)
            n += 1
        i += 1
    print(f'{i} blocos, {n} scripts em {out}')

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
