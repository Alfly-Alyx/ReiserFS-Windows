# Read UTF-8 names and tell them apart by case

## English

Names were read with the OEM code page, so accents were wrong. With `utf8`, one invalid name stopped the whole listing, and characters outside the basic plane were lost. `Makefile` and `makefile` opened the same file.

Names are now read as UTF-8 by default. Bytes that Windows cannot show become private characters U+F000 + byte, as Cygwin does, and are converted back exactly. An exact name wins over one that differs only by case. A buffer whose size was not set is fixed as well.

**Checked:** 32 difficult names, links and special files, and 200,000 random names, outside Windows. The same 32 names are listed and read by the driver on Windows Server 2022.

**Issues:** Fixes #14.

## Français

Les noms étaient lus avec la page de codes OEM : les accents étaient faux. Avec `utf8`, un seul nom invalide arrêtait la liste, et les caractères hors du plan de base étaient perdus. `Makefile` et `makefile` ouvraient le même fichier.

Les noms sont maintenant lus en UTF-8 par défaut. Les octets que Windows ne peut pas montrer deviennent des caractères privés U+F000 + octet, comme dans Cygwin, et sont reconvertis exactement. Un nom exact passe avant un nom qui ne diffère que par la casse. Une mémoire dont la taille n'était pas indiquée est aussi corrigée.

**Vérifié :** 32 noms difficiles, liens et fichiers spéciaux, et 200 000 noms au hasard, hors de Windows. Les 32 mêmes noms sont listés et lus par le pilote sous Windows Server 2022.

**Issues :** Fixes #14.
