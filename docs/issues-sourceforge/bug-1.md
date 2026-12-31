# [SF bugs 1] Stop Errors

Original ticket / Ticket d'origine : https://sourceforge.net/p/rfsd/bugs/1/

- Author / Auteur : sg1bc
- Date : 2005-08-04
- State on SourceForge / État sur SourceForge : open

## Description

> I was happy to find this driver, and I understand it's in beta.
> I have gotten 3 different stop errors with V2(winxppro).
> V1(win2k( had never stop error'ed it just didnt function properly for 
> large files or directories.
> one was BAD_POOL_REQUEST
> another was CORRUPTED_somethingorother (havn't been able to 
> get this one to show up agian)
> I also get an unlabeled one sometimes.
> This is generally while scrolling down in directories with large 
> numbers of files.
> If I can do anything else to help let me know (I dont generally 
> program or debug under windows.. I find it icky.)

### Comment by / Commentaire de nobody, 2005-08-05

> Logged In: NO 
> 
> i 2nd this.
> the driver installed fine, and showed my the directory tree
> of the rfs partition.
> however, upon selecting a file in windows explorer (i guess
> explorer tries to read some file data at this point) the
> system blue screens with an error like BAD_HEADER_something.
> can't remember exactly, and i don't want to repeat the
> process to find out either.
> 
> i'm running winXP sp2, all latest updates etc. on an nforce3
> platform with a sempron 3100+ -- incase that makes any
> difference to you.

### Comment by / Commentaire de nobody, 2005-08-05

> Logged In: NO 
> 
> re: above comment.
> BAD_POOL_HEADER was the stop error, identical to
> http://sourceforge.net/mailarchive/message.php?msg_id=12557978

### Comment by / Commentaire de nobody, 2005-08-16

> Logged In: NO 
> 
> Same problem here.  Happens when any access to files is made
> (i.e. moving, copying, opening files on the ReiserFS
> partition)...BSOD and complete shutdown of system.  Opens
> fine in explorer, but upon scrolling (just on /), = STOP
> error.  More luck in DOS, but same stop error on opening
> files as well.  Hope this is fixed in Final and appreciate
> the hardwork on this sorely needed project!

### Comment by / Commentaire de nobody, 2005-08-26

> Logged In: NO 
> 
> I have installed this driver and upon trying to load the
> music from my reiserfs partition into foobar2k (I have about
> 2000 files, not more then 50 in any folder) it reboots my
> machine. No BSOD here. I've tried it twice and since then
> I've removed the driver.
> 
> Could this have something to do with the fact that some of
> the files on that partition have characters from german
> which windows has trouble reading?
> 
> I'm looking forward to a release that actually works :)
