# Add user-mode read tests

## English

Builds the real rfsd.c, rfsdblock.c and read.c into a normal program and reads a generated ReiserFS image. Every allocation ends on a forbidden page, so a memory overflow stops the test.

**Checked:** On unmodified 0.27b, the basic reads pass; unaligned reads, sparse files and damaged metadata fail.

**Issues:** none reported.

## Français

Compile les vrais rfsd.c, rfsdblock.c et read.c dans un programme ordinaire, qui lit une image ReiserFS générée. Chaque allocation se termine contre une page interdite : un dépassement de mémoire arrête le test.

**Vérifié :** Sur la 0.27b d'origine, les lectures simples passent ; les lectures décalées, les fichiers creux et les métadonnées abîmées échouent.

**Issues :** aucune signalée.
