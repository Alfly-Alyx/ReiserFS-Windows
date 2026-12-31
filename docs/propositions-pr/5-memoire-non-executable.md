# Make non-paged pool non-executable

## English

Uses POOL_NX_OPTIN and ExInitializeDriverRuntime() so that NonPagedPool allocations are not executable on Windows 8 and later. Memory integrity (HVCI) expects this.

**Checked:** x64 Release build. The driver was not loaded in Windows.

**Issues:** Refs #10 ([SourceForge feature request 3](https://sourceforge.net/p/rfsd/feature-requests/3/)).

## Français

Utilise POOL_NX_OPTIN et ExInitializeDriverRuntime() pour que la mémoire NonPagedPool ne soit pas exécutable à partir de Windows 8, comme l'attend l'intégrité de la mémoire (HVCI).

**Vérifié :** Compilation x64 Release. Le pilote n'a pas été chargé dans Windows.

**Issues :** Refs #10 ([SourceForge feature request 3](https://sourceforge.net/p/rfsd/feature-requests/3/)).
