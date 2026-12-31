# [SF bugs 7] OS crash,writing protection / Systemabsturz,Schreibschutz

Original ticket / Ticket d'origine : https://sourceforge.net/p/rfsd/bugs/7/

- Author / Auteur : dr_miles
- Date : 2007-09-18
- State on SourceForge / État sur SourceForge : open

## Description

> ENGLISH:
> I\`ve installed the driver on my system, but if i enter some folders my system crash immediatly. (maybe it happens only at folders with much subfolders/files...)
> the 2nd error i have is that if i want to copy a file to this drive, windows means, that the drive is writing protected... i found no option where i can maybe disable this... but i think it\`s because this driver. Sry i thinks it\`s a good project and i know that it isn\`t simpel to write such a driver (I´m coding self), but i must say, that this driver at the moment is not usable on WinXP SP2... 
> 
> GERMAN/DEUTSCH:
> Ich habe den Treiber auf meinem System installiert, aber als ich einen unterordner aufmachte, stürzte mein System sofort ab. Es könnte sein, das dieser Fehelr nur bei Ordnern mit vielen Unterordnern/Dateien auftritt, aber das habe ich nicht soo ausführlcih getestet.. ist nur nur bei diesem 1 verzecihnis aufgefallen. Der 2.te Fehelr war, das als ich einen Ordner auf die Disk kopieren wollte, Windows mir brachte, das die Disk schreibgeschützt ist.. Hatte das bei einer Festpallte bis jetzt noch nie gehabt... Fand auch keien Option um das zu deaktivieren.. Denke, das es deswegen an dem Treiebr liegt.... Leider ist meines erachtens dieser Treiber momentan nicht benutzbar... zumindest auf meinem WinXP SP 2 system...

### Comment by / Commentaire de dr_miles, 2007-09-18

> - **priority**: 5 --> 6

### Comment by / Commentaire de dr_miles, 2007-09-18

> Logged In: YES 
> user_id=1892811
> Originator: YES
> 
> i add following info:
> Crashing happens if i go in 2 or 3 sublevel.. maybe /home/ni2.. in this file(? is this correct in english?) 
> i thinked that it happens on big files, but it seems that it is the 2-3 sublevel problem...

### Comment by / Commentaire de qj0n, 2008-02-05

> Logged In: YES 
> user_id=1481155
> Originator: NO
> 
> Writing protection is active, as the driver doesn't support writing onto partitions. At the moment no driver or software does.
