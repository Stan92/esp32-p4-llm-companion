# =============================================================================
# gen_icons.py — Dessine les icônes de l'interface et les écrit dans Icons.h
# =============================================================================
# La carte n'a pas de quoi lire un fichier SVG ou PNG à peu de frais. On dessine
# donc les icônes ICI, sur le PC, et on les range dans le firmware sous leur
# forme la plus simple : un tableau d'octets, un par point, qui donne l'opacité
# du trait (0 = transparent, 255 = plein). C'est le format « A8 » de LVGL.
# La COULEUR n'est pas dans l'image : c'est l'écran qui la choisit au moment de
# dessiner, ce qui permet de teinter la même icône en bleu, en vert ou en gris.
#
# Chaque icône est dessinée 8 fois trop grande puis réduite : la réduction fait
# la moyenne des points et donne des bords lisses (« anticrénelage »).
#
# Usage, depuis components\ui :   python tools\gen_icons.py
# (nécessite la bibliothèque Pillow : pip install pillow)
# =============================================================================
import os
from PIL import Image, ImageDraw

SCALE = 8       # facteur de suréchantillonnage
GRID = 24       # les icônes sont décrites sur une grille de 24 x 24, comme les icônes du web
STROKE = 2.0    # épaisseur du trait, en unités de grille


class Canvas:
    """Une feuille de dessin en niveaux de gris, avec des traits à bouts ronds."""

    def __init__(self, size):
        self.size = size                      # taille finale, en points d'écran
        self.k = size * SCALE / GRID          # facteur grille -> points de la grande image
        self.image = Image.new('L', (size * SCALE, size * SCALE), 0)
        self.draw = ImageDraw.Draw(self.image)
        self.w = STROKE * self.k

    def dot(self, x, y, r=None, fill=255):
        r = self.w / 2 if r is None else r * self.k
        self.draw.ellipse([x * self.k - r, y * self.k - r, x * self.k + r, y * self.k + r], fill=fill)

    def line(self, *points):
        """Ligne brisée passant par les points (x0, y0, x1, y1, ...), bouts et coudes ronds."""
        xy = [(points[i] * self.k, points[i + 1] * self.k) for i in range(0, len(points), 2)]
        self.draw.line(xy, fill=255, width=round(self.w), joint='curve')
        for i in range(0, len(points), 2):
            self.dot(points[i], points[i + 1])

    def arc(self, cx, cy, r, start, end):
        """Arc de cercle. Angles en degrés, 0 = à droite, sens horaire (comme LVGL)."""
        import math
        o = self.w / 2
        box = [cx * self.k - r * self.k - o, cy * self.k - r * self.k - o,
               cx * self.k + r * self.k + o, cy * self.k + r * self.k + o]
        self.draw.arc(box, start, end, fill=255, width=round(self.w))
        for a in (start, end):   # bouts ronds
            self.dot(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))

    def circle(self, cx, cy, r):
        self.arc(cx, cy, r, 0, 360)

    def result(self):
        """L'image réduite à sa taille finale."""
        return self.image.resize((self.size, self.size), Image.LANCZOS)


def wifi(c):
    # Trois arcs en éventail et un point : le symbole habituel du Wi-Fi.
    c.arc(12, 19, 14, 225, 315)
    c.arc(12, 19, 9, 225, 315)
    c.arc(12, 19, 4.5, 225, 315)
    c.dot(12, 19, r=1.6)


def air(c):
    # Trois souffles de vent, dont deux s'enroulent au bout.
    c.line(3, 8, 13, 8)
    c.arc(13, 5.5, 2.5, 270, 90)
    c.line(3, 12, 18, 12)
    c.arc(18, 15, 3, 270, 90)
    c.line(3, 16, 10, 16)


def cloud(c, dy=0):
    # Un nuage = le contour de trois disques et d'un socle réunis. On dessine la forme
    # pleine, puis la même forme un peu plus petite en noir : il reste le contour.
    # dy remonte le nuage (valeur négative) pour laisser de la place à ce qui en tombe.
    def shape(grow, fill):
        for (x, y, r) in ((8, 14.5, 4), (12.5, 11, 5.5), (17, 14.5, 3.5)):
            c.dot(x, y + dy, r=r + grow, fill=fill)
        k = c.k
        c.draw.rectangle([8 * k, (14.5 + dy - grow) * k, 17 * k, (18.5 + dy + grow) * k], fill=fill)
    shape(STROKE / 2, 255)
    shape(-STROKE / 2, 0)


def rain(c):
    # La pluie : un nuage remonté et trois gouttes obliques.
    cloud(c, -3.5)
    for x in (8.5, 12.5, 16.5):
        c.line(x, 19.5, x - 1, 22)


def snow(c):
    # La neige : un nuage remonté et trois flocons (des points).
    cloud(c, -3.5)
    for x in (8, 12.5, 17):
        c.dot(x, 21, r=1.3)


def storm(c):
    # L'orage : un nuage remonté et un éclair.
    cloud(c, -3.5)
    c.line(13.5, 18, 10.5, 20.5, 14, 20.5, 11.5, 23)


def fog(c):
    # Le brouillard : trois traits horizontaux de longueurs inégales.
    c.line(5, 8, 19, 8)
    c.line(3, 12.5, 21, 12.5)
    c.line(6, 17, 18, 17)


def barometer(c):
    # Un baromètre : un cadran ouvert vers le bas et son aiguille.
    c.arc(12, 13, 8.5, 150, 30)
    c.line(12, 13, 15.5, 8)
    c.dot(12, 13, r=1.6)


def close(c):
    # Une croix : fermer le panneau.
    c.line(6, 6, 18, 18)
    c.line(18, 6, 6, 18)


def arrow_down(c):
    # Une flèche vers le bas : la pression baisse.
    c.line(12, 4, 12, 20)
    c.line(6, 14, 12, 20, 18, 14)


def bell(c):
    # Une cloche : le dôme, les flancs, le rebord et le battant. Le réveil est activé.
    c.arc(12, 11, 6, 180, 360)
    c.line(6, 11, 6, 16, 4, 18.5, 20, 18.5, 18, 16, 18, 11)
    c.dot(12, 21.5)


def arrow_up(c):
    # Une flèche vers le haut : la pression monte.
    c.line(12, 20, 12, 4)
    c.line(6, 10, 12, 4, 18, 10)


def timer(c):
    # Un chronomètre : le cadran, deux aiguilles, le bouton du dessus.
    c.circle(12, 13.5, 7.5)
    c.line(12, 9.5, 12, 13.5, 14.8, 15.3)
    c.line(9.5, 2.5, 14.5, 2.5)


def pomodoro(c):
    # Une tomate (« pomodoro » en italien) : un rond et deux feuilles.
    c.circle(12, 14, 7.5)
    c.line(12, 6.5, 12, 3)
    c.line(8.5, 4.5, 12, 6.5, 15.5, 4.5)


def note(c):
    # Une feuille avec trois lignes d'écriture.
    c.line(5.5, 3.5, 18.5, 3.5, 18.5, 20.5, 5.5, 20.5, 5.5, 3.5)
    c.line(9, 8.5, 15, 8.5)
    c.line(9, 12, 15, 12)
    c.line(9, 15.5, 12.5, 15.5)


def bars(c):
    # Trois barres de hauteurs différentes : un bilan.
    c.line(5.5, 20, 5.5, 11)
    c.line(12, 20, 12, 4)
    c.line(18.5, 20, 18.5, 14)


def chart(c):
    # Deux axes et une courbe en dents de scie qui monte : un graphique.
    c.line(4, 3.5, 4, 20, 20.5, 20)
    c.line(7.5, 15.5, 11, 10.5, 14.5, 13.5, 19.5, 6.5)


def sun(c):
    # Un soleil : un rond et huit rayons. Sert à la tuile des prévisions.
    import math
    c.circle(12, 12, 4)
    for step in range(8):
        a = math.radians(step * 45)
        c.line(12 + 7.2 * math.cos(a), 12 + 7.2 * math.sin(a), 12 + 9.5 * math.cos(a), 12 + 9.5 * math.sin(a))


def sliders(c):
    # Trois curseurs : une ligne et un bouton chacun, à des positions différentes. Les réglages.
    for (y, knob) in ((6, 15.5), (12, 8.5), (18, 13.5)):
        c.line(3.5, y, 20.5, y)
        c.dot(knob, y, r=2.9)


# --- Les icônes de la page des réglages, plus petites (une par ligne de la liste) ---

def speaker(c):
    # Un haut-parleur vu de profil et deux ondes : le volume.
    c.line(4, 9.5, 7.5, 9.5, 12, 5.5, 12, 18.5, 7.5, 14.5, 4, 14.5, 4, 9.5)
    c.arc(13, 12, 3.5, -45, 45)
    c.arc(13, 12, 7.5, -45, 45)


def clock(c):
    # Un cadran et deux aiguilles : l'horloge de veille.
    c.circle(12, 12, 8.5)
    c.line(12, 7.5, 12, 12, 15, 14)


def moon(c):
    # Un croissant de lune : un disque dont on retire un autre disque, décalé.
    c.dot(11, 13, r=8.5)
    c.dot(15.5, 8.5, r=7.5, fill=0)


def screen(c):
    # Un écran sur son pied : l'extinction de l'écran.
    c.line(4, 5, 20, 5, 20, 16, 4, 16, 4, 5)
    c.line(9, 20, 15, 20)


def globe(c):
    # Un globe : le tour, l'équateur et deux méridiens. La page web de la carte.
    c.circle(12, 12, 8.5)
    c.line(3.5, 12, 20.5, 12)
    # Chaque méridien est un arc d'un cercle plus grand, qui passe par les deux pôles.
    c.arc(19.03, 12, 11.03, 129.6, 230.4)
    c.arc(4.97, 12, 11.03, -50.4, 50.4)


def person(c):
    # Une silhouette qui marche : le détecteur de mouvement.
    c.dot(12, 4.5, r=2.4)
    c.line(12, 9, 12, 14.5)
    c.line(7.5, 12.5, 12, 9.5, 16.5, 12.5)
    c.line(8.5, 20.5, 12, 14.5, 15.5, 20.5)


def flip(c):
    # Deux flèches tête-bêche : l'écran retourné, tête en bas.
    c.line(8, 19, 8, 5)
    c.line(4.5, 8.5, 8, 5, 11.5, 8.5)
    c.line(16, 5, 16, 19)
    c.line(12.5, 15.5, 16, 19, 19.5, 15.5)


def battery(c):
    # Une batterie couchée : le boîtier, sa borne à droite, et deux barres de charge.
    c.line(3, 7.5, 18, 7.5, 18, 16.5, 3, 16.5, 3, 7.5)
    c.line(21.5, 10.5, 21.5, 13.5)
    c.line(7, 11, 7, 13)
    c.line(11, 11, 11, 13)


def chevron(c):
    # Une pointe vers la droite : « toucher pour passer à la valeur suivante ».
    c.line(9, 5, 16, 12, 9, 19)


def quote(c):
    # Des guillemets français : deux pointes vers la gauche. Les citations de l'horloge.
    c.line(11, 6.5, 5.5, 12, 11, 17.5)
    c.line(18.5, 6.5, 13, 12, 18.5, 17.5)


def smile(c):
    # Un visage qui sourit : le bonjour et le bonsoir.
    c.circle(12, 12, 8.5)
    c.dot(9, 10, r=1.3)
    c.dot(15, 10, r=1.3)
    c.arc(12, 12, 4.5, 30, 150)


# --- La ligne du haut de l'horloge de veille : deux petits dessins PLEINS, lisibles à 14 points ---

def thermometer(c):
    # Un thermomètre : une tige épaisse à bout rond, et son réservoir.
    c.dot(12, 5.5, r=2.6)
    c.draw.rectangle([(12 - 2.6) * c.k, 5.5 * c.k, (12 + 2.6) * c.k, 16 * c.k], fill=255)
    c.dot(12, 17, r=5)


def droplet(c):
    # Une goutte : un disque surmonté d'une pointe. L'humidité.
    c.dot(12, 15, r=6.5)
    c.draw.polygon([(12 * c.k, 2.5 * c.k), (6.2 * c.k, 12 * c.k), (17.8 * c.k, 12 * c.k)], fill=255)


# --- L'écran des messages ---

def tail(c):
    # La pointe d'une bulle de dialogue : un triangle plein, pointe en bas.
    c.draw.polygon([(1 * c.k, 0), (23 * c.k, 0), (12 * c.k, 15 * c.k)], fill=255)


def big_check(c):
    # Une coche : l'annonce dit que tout va bien.
    c.line(6, 12.5, 10.5, 17, 18, 7.5)


def big_cross(c):
    # Une croix : l'annonce dit que quelque chose a échoué.
    c.line(7, 7, 17, 17)
    c.line(17, 7, 7, 17)


def big_info(c):
    # Un « i » : une annonce sans bonne ni mauvaise nouvelle.
    c.dot(12, 6.5, r=1.5)
    c.line(12, 11, 12, 18)


# nom dans le code C++, fonction de dessin, taille en points d'écran
ICONS = [
    ('Wifi', wifi, 18),
    ('Air', air, 24),
    ('Cloud', cloud, 24),
    ('Timer', timer, 24),
    ('Pomodoro', pomodoro, 24),
    ('Note', note, 24),
    ('Bars', bars, 24),
    ('Chart', chart, 24),
    ('Sun', sun, 24),
    ('Sliders', sliders, 24),
    ('Speaker', speaker, 18),
    ('Brightness', sun, 18),
    ('Clock', clock, 18),
    ('Moon', moon, 18),
    ('Screen', screen, 18),
    ('Globe', globe, 18),
    ('Person', person, 18),
    ('Quote', quote, 18),
    ('Smile', smile, 18),
    ('Flip', flip, 18),
    ('Battery', battery, 18),
    ('Chevron', chevron, 12),
    # Le panneau des prévisions : le temps de chaque jour, dans l'ordre des six mots
    # de météo (soleil, nuages, pluie, neige, orage, brouillard), puis le baromètre.
    ('DaySun', sun, 20),
    ('DayCloud', cloud, 20),
    ('DayRain', rain, 20),
    ('DaySnow', snow, 20),
    ('DayStorm', storm, 20),
    ('DayFog', fog, 20),
    ('Barometer', barometer, 20),
    ('Close', close, 18),
    ('ArrowDown', arrow_down, 14),
    ('ArrowUp', arrow_up, 14),
    ('Bell', bell, 14),
    ('Thermometer', thermometer, 14),
    ('Droplet', droplet, 14),
    ('Tail', tail, 24),
    ('BigCheck', big_check, 44),
    ('BigCross', big_cross, 44),
    ('BigInfo', big_info, 44),
]


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    lines = [
        '// ============================================================================',
        '// Icons.h — FICHIER GÉNÉRÉ par tools\\gen_icons.py : ne pas le modifier à la main.',
        '// ============================================================================',
        '// Chaque icône est un tableau d\'octets, un par point, ligne par ligne : l\'opacité',
        '// du trait (0 = transparent, 255 = plein). La couleur est choisie à l\'affichage.',
        '#pragma once',
        '',
        '#include <cstdint>',
        '',
        'namespace companion::ui::icons {',
        '',
    ]
    preview = Image.new('L', (len(ICONS) * 28, 28), 0)
    for index, (name, function, size) in enumerate(ICONS):
        canvas = Canvas(size)
        function(canvas)
        image = canvas.result()
        preview.paste(image, (index * 28 + 2, 2))
        data = image.tobytes()
        lines.append(f'    inline constexpr int k{name}Size = {size};')
        lines.append(f'    inline constexpr uint8_t k{name}[{size} * {size}] = {{')
        for row in range(size):
            chunk = data[row * size:(row + 1) * size]
            lines.append('        ' + ','.join(str(b) for b in chunk) + ',')
        lines.append('    };')
        lines.append('')
    lines.append('} // namespace companion::ui::icons')
    lines.append('')
    with open(os.path.join(here, '..', 'Icons.h'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines))
    # Une planche de contrôle, agrandie, pour vérifier les dessins à l'œil.
    preview.resize((preview.width * 6, preview.height * 6), Image.NEAREST).save(os.path.join(here, 'icons_apercu.png'))
    print(f'{len(ICONS)} icones ecrites dans Icons.h ; apercu dans tools\\icons_apercu.png')


if __name__ == '__main__':
    main()
