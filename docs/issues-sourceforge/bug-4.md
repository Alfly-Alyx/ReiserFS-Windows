# [SF bugs 4] Incomplete installation instructions

Original ticket / Ticket d'origine : https://sourceforge.net/p/rfsd/bugs/4/

- Author / Auteur : giksos
- Date : 2005-11-16
- State on SourceForge / État sur SourceForge : open

## Description

> Pre-release v.2:
> 
> when doing what is said in the readme file and trying
> to start the service, windows complaints that it cannot
> find the service file. Which is obvious, because the
> registry data shipped with the program does not contain
> any information about the sys file that has to be executed.
> 
> Had to take the inf-file from ext2fsd and change all
> occurences of ext2fsd into rfsdfsd - then it works.
> 
> Other thing: does the key 
> ForceExt3Writing
> from ext2fsd really has to be in the reg-file for
> reiserFS the way it is now?
> 
> Misha

### Comment by / Commentaire de maffo999, 2006-06-12

> Logged In: YES 
> user_id=1538590
> 
> but where i've to put that .inf file?
