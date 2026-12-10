# =============================================================================
# gen_sprites.py — Dessine les éléments de la scène météo et les écrit dans WeatherSprites.h
# =============================================================================
# La scène météo (soleil, lune, nuages, pluie...) est faite de petits dessins que
# l'écran déplace, fait tourner ou fait apparaître. Comme pour les icônes, on les
# dessine ICI, sur le PC, et on les range dans le firmware sous la forme la plus
# simple : un octet d'opacité par point (format « A8 » de LVGL). La couleur est
# choisie par l'écran au moment de dessiner : le même nuage sert en clair, en gris
# et en sombre.
#
# Chaque dessin est fait 8 fois trop grand puis réduit, ce qui lisse les bords.
#
# Usage, depuis components\ui :   python tools\gen_sprites.py
# (nécessite la bibliothèque Pillow : pip install pillow)
# =============================================================================
import math
import os
from PIL import Image, ImageDraw

SCALE = 8   # facteur de suréchantillonnage


def canvas(width, height):
    image = Image.new('L', (width * SCALE, height * SCALE), 0)
    return image, ImageDraw.Draw(image)


def shrink(image, width, height):
    return image.resize((width, height), Image.LANCZOS)


def cloud(width):
    # Un nuage : trois disques (une bosse à gauche, une grosse au milieu, une à droite)
    # posés sur un socle plat. Le dessin est décrit dans un cadre de 64 x 40.
    height = round(width * 40 / 64)
    image, draw = canvas(width, height)
    k = width * SCALE / 64
    for (cx, cy, r) in ((15.5, 26, 12), (31.5, 18.1, 17), (47.5, 24.5, 13.5)):
        draw.ellipse([(cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k], fill=255)
    draw.rectangle([15.5 * k, 26 * k, 47.5 * k, 38 * k], fill=255)
    return shrink(image, width, height)


def quadratic(p0, p1, p2, steps=40):
    """Les points d'une courbe de Bézier du second degré (un départ, un point de contrôle, une arrivée)."""
    points = []
    for i in range(steps + 1):
        t = i / steps
        x = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t ** 2 * p2[0]
        y = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t ** 2 * p2[1]
        points.append((x, y))
    return points


def hills(curves):
    # Une ligne de collines sur toute la largeur de la scène (296 x 34) : la silhouette
    # suit les courbes données, et tout ce qui est dessous est plein.
    width, height = 296, 34
    image, draw = canvas(width, height)
    outline = []
    for curve in curves:
        outline += quadratic(*curve)
    outline += [(width, height), (0, height)]
    draw.polygon([(x * SCALE, y * SCALE) for (x, y) in outline], fill=255)
    return shrink(image, width, height)


def hills_back():
    return hills([((0, 18), (40, 4), (84, 12)), ((84, 12), (128, 20), (176, 14)), ((176, 14), (236, 4), (296, 18))])


def hills_front():
    return hills([((0, 26), (60, 14), (130, 22)), ((130, 22), (200, 30), (296, 16))])


def rays():
    # Les douze rayons du soleil, longs et courts en alternance, autour d'un centre vide
    # (le disque du soleil est dessiné à part : lui ne tourne pas).
    size = 96
    image, draw = canvas(size, size)
    for i in range(12):
        a = math.radians(i * 30)
        r1, r2 = 26, (39 if i % 2 == 0 else 33)
        p = [((48 + r * math.cos(a)) * SCALE, (48 + r * math.sin(a)) * SCALE) for r in (r1, r2)]
        draw.line(p, fill=255, width=4 * SCALE)
        for (x, y) in p:   # bouts ronds
            draw.ellipse([x - 2 * SCALE, y - 2 * SCALE, x + 2 * SCALE, y + 2 * SCALE], fill=255)
    return shrink(image, size, size)


def moon(phase):
    # La partie ÉCLAIRÉE de la lune pour une phase donnée (1 à 7 ; 4 = pleine lune), dans
    # un carré de 40 points. Le disque sombre de la lune entière est dessiné par l'écran.
    #
    # Le bord de la partie éclairée (le « terminateur ») est, vu de la Terre, une demi-ellipse
    # dont la largeur varie avec la phase : nulle aux quartiers, égale au rayon à la nouvelle
    # et à la pleine lune. Dans l'hémisphère nord, la lune croissante est éclairée à droite.
    size, radius = 40, 19
    big = size * SCALE
    image = Image.new('L', (big, big), 0)
    pixels = image.load()
    p = phase / 8                                   # fraction du cycle : 0,5 = pleine lune
    rx = radius * abs(math.cos(2 * math.pi * p))    # demi-largeur du terminateur
    waxing = p < 0.5
    gibbous = 0.25 < p < 0.75                       # plus de la moitié du disque est éclairée
    for j in range(big):
        y = (j + 0.5) / SCALE - size / 2
        if abs(y) >= radius:
            continue
        edge = math.sqrt(radius * radius - y * y)   # demi-largeur du disque à cette hauteur
        limit = rx * edge / radius                  # position du terminateur à cette hauteur
        for i in range(big):
            x = (i + 0.5) / SCALE - size / 2
            if abs(x) > edge:
                continue
            side = x if waxing else -x              # > 0 du côté éclairé
            lit = side > -limit if gibbous else side > limit
            if lit:
                pixels[i, j] = 255
    return shrink(image, size, size)


def bolt():
    # Un éclair : un zigzag plein.
    width, height = 30, 46
    image, draw = canvas(width, height)
    shape = [(18, 0), (3, 25), (13, 25), (9, 46), (27, 18), (16, 18)]
    draw.polygon([(x * SCALE, y * SCALE) for (x, y) in shape], fill=255)
    return shrink(image, width, height)


def drop(width, height, thickness):
    # Une goutte de pluie : un trait court, penché, aux bouts ronds.
    image, draw = canvas(width, height)
    half = thickness / 2
    p = [((width - half - 0.5) * SCALE, (half + 0.5) * SCALE), ((half + 0.5) * SCALE, (height - half - 0.5) * SCALE)]
    draw.line(p, fill=255, width=round(thickness * SCALE))
    for (x, y) in p:
        draw.ellipse([x - half * SCALE, y - half * SCALE, x + half * SCALE, y + half * SCALE], fill=255)
    return shrink(image, width, height)


def corner(right):
    # Un cache de coin : plein partout SAUF dans le quart de disque. Posé sur un coin de la
    # scène et peint de la couleur du fond, il arrondit ce coin par-dessus ce qui y passe.
    size = 16
    image, draw = canvas(size, size)
    draw.rectangle([0, 0, size * SCALE, size * SCALE], fill=255)
    cx = 0 if right else size
    draw.ellipse([(cx - size) * SCALE, 0, (cx + size) * SCALE, 2 * size * SCALE], fill=0)
    return shrink(image, size, size)


# nom dans le code C++, image
SPRITES = [
    ('CloudSmall', cloud(60)),
    ('CloudMedium', cloud(80)),
    ('CloudLarge', cloud(122)),
    ('HillsBack', hills_back()),
    ('HillsFront', hills_front()),
    ('Rays', rays()),
    ('Bolt', bolt()),
    ('Drop', drop(6, 14, 3)),
    ('DropFar', drop(5, 9, 2.4)),
    ('CornerLeft', corner(False)),
    ('CornerRight', corner(True)),
] + [(f'Moon{phase}', moon(phase)) for phase in range(1, 8)]


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    lines = [
        '// ============================================================================',
        '// WeatherSprites.h — FICHIER GÉNÉRÉ par tools\\gen_sprites.py : ne pas le modifier à la main.',
        '// ============================================================================',
        '// Les dessins de la scène météo. Chacun est un tableau d\'octets, un par point, ligne',
        '// par ligne : l\'opacité (0 = transparent, 255 = plein). La couleur est choisie à l\'affichage.',
        '#pragma once',
        '',
        '#include <cstdint>',
        '',
        'namespace companion::ui::sprites {',
        '',
    ]
    total = 0
    sheet_width = sum(image.width + 6 for (_, image) in SPRITES)
    sheet = Image.new('L', (sheet_width, 84), 0)
    x = 3
    for (name, image) in SPRITES:
        width, height = image.size
        data = image.tobytes()
        total += len(data)
        sheet.paste(image, (x, 4))
        x += width + 6
        lines.append(f'    inline constexpr int k{name}Width = {width};')
        lines.append(f'    inline constexpr int k{name}Height = {height};')
        lines.append(f'    inline constexpr uint8_t k{name}[{width} * {height}] = {{')
        for row in range(height):
            lines.append('        ' + ','.join(str(b) for b in data[row * width:(row + 1) * width]) + ',')
        lines.append('    };')
        lines.append('')
    lines.append('} // namespace companion::ui::sprites')
    lines.append('')
    with open(os.path.join(here, '..', 'WeatherSprites.h'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines))
    # Une planche de contrôle, pour vérifier les dessins à l'œil.
    sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(os.path.join(here, 'sprites_apercu.png'))
    print(f'{len(SPRITES)} dessins ({total} octets) ecrits dans WeatherSprites.h ; apercu dans tools\\sprites_apercu.png')


if __name__ == '__main__':
    main()
