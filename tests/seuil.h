/* Sous ce nombre de blocs libres, un groupe qui a rendu des blocs est aussitot valide (transact.c). */
extern unsigned long FewBlocks;
/* Le temps n'avance que si l'essai le veut */
#undef KeQueryInterruptTime
#define KeQueryInterruptTime() SimClock
extern unsigned __int64 SimClock;
