# A failed mount no longer crashes Windows

## English

When a mount failed, the cache of the volume stayed behind and the volume was half mounted: Windows could crash later. A disk unplugged during the mount could also crash it. Everything is now undone, and a disk that cannot be read is simply not recognized.

**Branch:** `fix/montage-echoue`.

**Checked:** Windows Server 2022, x64: volumes unplugged and mounted again during writing, four times, without a crash. The two crashes seen before have not come back.

**Issues:** none reported.

## Français

Quand un montage échouait, le cache du volume restait derrière et le volume était à moitié monté : Windows pouvait planter plus tard. Un disque arraché pendant le montage pouvait aussi le planter. Tout est maintenant défait, et un disque illisible n'est simplement pas reconnu.

**Branche :** `fix/montage-echoue`.

**Vérifié :** Windows Server 2022, x64 : volumes arrachés et remontés pendant l'écriture, quatre fois, sans plantage. Les deux plantages vus avant ne sont pas revenus.

**Issues :** aucune signalée.
