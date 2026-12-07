# Polices

`Inter-400.ttf`, `Inter-500.ttf`, `Inter-600.ttf` : la police **Inter** (Rasmus Andersson), en trois
graisses : normale, moyenne et demi-grasse. Licence SIL Open Font License 1.1 : utilisation, copie et
redistribution autorisées, y compris dans un produit.

Ce sont des **sous-ensembles « latin »** (67 Ko chacun au lieu de 400), téléchargés le 07/12/2026 depuis
le projet Fontsource :

```
https://cdn.jsdelivr.net/fontsource/fonts/inter@latest/latin-400-normal.ttf   (puis 500 et 600)
```

Ils contiennent les lettres accentuées du français, `œ`, `°`, `·`, `…`, les guillemets et
l'espace insécable (vérifié à la main le jour du téléchargement). Ils ne contiennent **pas** les
autres alphabets : un caractère absent s'affiche comme un petit rectangle.

Les fichiers sont intégrés tels quels dans le firmware (voir `EMBED_FILES` dans `CMakeLists.txt`) et
dessinés à la demande par FreeType : aucune conversion préalable, n'importe quelle taille.

La police précédente, DejaVu Sans (720 Ko), a été retirée le même jour.
