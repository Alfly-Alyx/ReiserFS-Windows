# Replay the journal in memory

## English

rfsd ignored the journal. After a volume was unplugged or Linux stopped abruptly, it could show an old state, or no file at all when the root of the tree was only good in the journal.

The driver now reads the journal at mount time and keeps a table of the blocks whose latest version is still there. Reads go through this table. **Nothing is written to the disk.** A transaction cut short is ignored, with those after it. If the journal cannot be read or logs an impossible block, the volume is not mounted, as in Linux. A journal on another disk is still ignored.

**Checked:** On a real image, the last 6 transactions were set back to "not replayed" and the 866 blocks they hold were overwritten with random data, and the root block number with a wrong one. All 3483 files read back identical, and `reiserfsck` rebuilds the same tree from the same journal. The generated test image covers a journal that wraps around, an older transaction and one cut short. x64 build. Loaded on Windows Server 2022: a volume whose tree is only good in the journal is read correctly.

**Based on:** `integration/0.28`.

**Issues:** none reported.

## Français

rfsd ignorait le journal. Après un arrachage ou un arrêt brutal de Linux, il pouvait montrer un état ancien, ou aucun fichier si la racine de l'arbre n'était bonne que dans le journal.

Le pilote lit maintenant le journal au montage et garde une table des blocs dont la dernière version s'y trouve encore. Les lectures passent par cette table. **Rien n'est écrit sur le disque.** Une transaction coupée est ignorée, ainsi que les suivantes. Si le journal est illisible ou cite un bloc impossible, le volume n'est pas monté, comme sous Linux. Un journal placé sur un autre disque reste ignoré.

**Vérifié :** Sur une vraie image, les 6 dernières transactions ont été remises à l'état « non rejouées », les 866 blocs qu'elles contiennent remplacés par des données au hasard, et le numéro du bloc racine par un faux. Les 3483 fichiers sont relus à l'identique, et `reiserfsck` reconstruit le même arbre à partir du même journal. L'image de test générée couvre un journal qui repasse par le début, une transaction ancienne et une autre coupée. Compilation x64. Chargé sous Windows Server 2022 : un volume dont l'arbre n'est bon que dans le journal est lu correctement.

**S'appuie sur :** `integration/0.28`.

**Issues :** aucune signalée.
