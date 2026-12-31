# Get the exact partition size on GPT disks

## English

IOCTL_DISK_GET_PARTITION_INFO only supports MBR disks. The driver then used the disk geometry, which is rounded down. It now asks for IOCTL_DISK_GET_LENGTH_INFO and keeps the old values as a fallback.

**Checked:** x64 Release build. Not tried on a GPT disk. The driver was not loaded in Windows.

**Issues:** none reported.

## Français

IOCTL_DISK_GET_PARTITION_INFO ne prend en charge que les disques MBR. Le pilote utilisait alors la géométrie du disque, arrondie vers le bas. Il demande maintenant IOCTL_DISK_GET_LENGTH_INFO et garde les anciennes valeurs en secours.

**Vérifié :** Compilation x64 Release. Non essayé sur un disque GPT. Le pilote n'a pas été chargé dans Windows.

**Issues :** aucune signalée.
