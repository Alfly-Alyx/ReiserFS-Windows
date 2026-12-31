; Installateur de rfsd : driver, outils de verification et de formatage, VolFormat s'il est absent ou ancien.
; Se compile avec build.ps1, qui donne SYS, OUTILS et SORTIE.
; rfsd-setup.exe /S installe sans fenetre, VolFormat compris ; /NOVOLFORMAT laisse VolFormat de cote. Codes de sortie :
;   0  tout est en place, le driver tourne
;   3  rien d'installe : fichiers non ecrits, Windows non pris en charge, ou desinstallation a finir par un redemarrage
;   4  installe, mais Windows a refuse de demarrer le driver
;   3010  installe, mais Windows doit redemarrer : driver mis a jour ou ecriture allumee pendant qu'il tournait,
;         ou volume deja branche et utilise
; Un driver de systeme de fichiers ne se decharge pas : une mise a jour finit au redemarrage, sans gener les volumes ouverts.
; VolFormat est facultatif : son absence ne change pas le code de sortie.
Unicode true
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!include "LogicLib.nsh"
!include "WordFunc.nsh"

!define NOM "rfsd"
!define AFFICHE "ReiserFS for Windows"
!define VERSION "0.28"
!define DESINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\${NOM}"
!define FORMATS "Software\VolFormat\FileSystems"
!define VERIFS "Software\VolFormat\Checkers"
; Superbloc ReiserFS a 64 Kio (trois formats), sans marque d'ext, de XFS ou de HFS+ : une ancienne marque ReiserFS peut rester sous eux.
!define AUTRES "+1080!53EF+0!58465342+1024!482B+1024!4858"
!define MARQUES "65588:5265497345724673${AUTRES} 65588:526549734572324673${AUTRES} 65588:526549734572334673${AUTRES}"

; Une version precise et son empreinte, ecrites ici : une empreinte telechargee avec le fichier
; ne protegerait de rien, et l'adresse "latest" peut changer de contenu.
!define VF_VERSION "1.1"
!define VF_ADRESSE "https://github.com/Alfly-Alyx/VolFormat/releases/download/v${VF_VERSION}/VolFormat-setup.exe"
!define VF_SHA256 "cd63ab86bc045abc18fac3c3b4c89a22dec5d07de55866503b1b6a923e92e166"

!define SERVICE "SYSTEM\CurrentControlSet\Services\${NOM}"
!define JOURNAL "SYSTEM\CurrentControlSet\Services\EventLog\System\rfsd"
!define TACHE "ReiserFS for Windows\Optimize"
!define ALERTE "ReiserFS for Windows\Damage alert"
; Menu du clic droit, volumes LUKS. Sur les disques, pour tout le monde. Sur "Ce PC", Windows reserve sa cle machine a
; TrustedInstaller : on ne force rien, l'entree va dans la cle de chaque utilisateur qui a une session ouverte.
!define MENU_DISQUE "Software\Classes\Drive\shell\ReiserFS.Unlock"
!define MENU_PC "CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell\ReiserFS.Unlock"

Name "${AFFICHE}"
Caption "${AFFICHE} ${VERSION}"
OutFile "${SORTIE}"
RequestExecutionLevel admin
ShowInstDetails show
ShowUninstDetails show

; La meme fenetre que les installateurs des autres drivers, sans rien partager avec eux
Icon "..\..\setup\reiserfs.ico"
UninstallIcon "..\..\setup\reiserfs.ico"
LicenseData "..\..\COPYING.TXT"
Page license
Page custom Choix ChoixFait
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles
LoadLanguageFile "${NSISDIR}\Contrib\Language files\English.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\French.nlf"

Var VeutVolFormat       ; 1 : la case est cochee
Var Case
Var Souligne
Var Icone

LangString CHOISIR ${LANG_ENGLISH} "Choose what you want to install."
LangString CHOISIR ${LANG_FRENCH} "Choisissez ce que vous voulez installer."
LangString PILOTE ${LANG_ENGLISH} "Driver"
LangString PILOTE ${LANG_FRENCH} "Pilote"
LangString PILOTE_DOC ${LANG_ENGLISH} "Driver documentation (GitHub)"
LangString PILOTE_DOC ${LANG_FRENCH} "Documentation du pilote (GitHub)"
LangString PILOTE_LIEN ${LANG_ENGLISH} "https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/main/README.md"
LangString PILOTE_LIEN ${LANG_FRENCH} "https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/main/README.fr.md"
LangString VF_CASE ${LANG_ENGLISH} "VolFormat (formatting utility)"
LangString VF_CASE ${LANG_FRENCH} "VolFormat (utilitaire de formatage)"
LangString VF_TEXTE ${LANG_ENGLISH} "VolFormat is a formatting utility. Right-click a drive in the Explorer (on Windows 11, “Show more options”), then “Format (other file systems)...”. Formats: ReiserFS, NTFS, exFAT, FAT32 (also above 32 GB) and, depending on the size of the volume or the edition of Windows, FAT, UDF and ReFS.$\r$\nIt also lets chkdsk of Windows check and repair the volumes of other compatible drivers. It is downloaded from GitHub."
LangString VF_TEXTE ${LANG_FRENCH} "VolFormat est un utilitaire de formatage. Clic droit sur un lecteur dans l’Explorateur (sous Windows 11, « Afficher plus d’options »), puis « Formater (autres systèmes de fichiers)... ». Formats : ReiserFS, NTFS, exFAT, FAT32 (même au-delà de 32 Go) et, selon la taille du volume ou l’édition de Windows, FAT, UDF et ReFS.$\r$\nIl permet aussi au chkdsk de Windows de vérifier et réparer les volumes d’autres pilotes compatibles. Il est téléchargé depuis GitHub."
LangString VF_DOC ${LANG_ENGLISH} "VolFormat documentation (GitHub)"
LangString VF_DOC ${LANG_FRENCH} "Documentation de VolFormat (GitHub)"
LangString VF_LIEN ${LANG_ENGLISH} "https://github.com/Alfly-Alyx/VolFormat/blob/main/README.md"
LangString VF_LIEN ${LANG_FRENCH} "https://github.com/Alfly-Alyx/VolFormat/blob/main/README.fr.md"

LangString WINDOWS ${LANG_ENGLISH} "${AFFICHE} needs Windows 10 version 2004 or later, 64-bit (x64)."
LangString WINDOWS ${LANG_FRENCH} "${AFFICHE} demande Windows 10 version 2004 ou plus récent, en 64 bits (x64)."
LangString FICHIERS ${LANG_ENGLISH} "The files could not be written."
LangString FICHIERS ${LANG_FRENCH} "Les fichiers n'ont pas pu être écrits."
LangString DEMARRAGE ${LANG_ENGLISH} "Everything is installed, but Windows did not start the driver (sc.exe code $1)."
LangString DEMARRAGE ${LANG_FRENCH} "Tout est installé, mais Windows n'a pas démarré le driver (code $1 de sc.exe)."
LangString SIGNATURE ${LANG_ENGLISH} "Everything is installed, but Windows refuses the driver: it only has a test signature.$\r$\n$\r$\n$3Run this command as administrator, then restart Windows:$\r$\nbcdedit /set testsigning on$\r$\n$\r$\nThe driver will then start by itself. This lowers the protection of Windows: do it only on a test machine."
LangString SIGNATURE ${LANG_FRENCH} "Tout est installé, mais Windows refuse le driver : il n'a qu'une signature de test.$\r$\n$\r$\n$3Lancer cette commande en administrateur, puis redémarrer Windows :$\r$\nbcdedit /set testsigning on$\r$\n$\r$\nLe driver démarrera alors tout seul. Cela réduit la protection de Windows : à faire seulement sur une machine d'essai."
LangString SECUREBOOT ${LANG_ENGLISH} "First turn off Secure Boot in the firmware settings of the machine: it is on, and Windows refuses test mode while it is.$\r$\n"
LangString SECUREBOOT ${LANG_FRENCH} "Désactiver d'abord le Secure Boot dans les réglages du micrologiciel de la machine : il est actif, et Windows refuse alors le mode test.$\r$\n"
LangString REDEMARRER ${LANG_ENGLISH} "Everything is installed. Restart Windows to finish."
LangString REDEMARRER ${LANG_FRENCH} "Tout est installé. Redémarrer Windows pour finir."
LangString A_FINIR ${LANG_ENGLISH} "${AFFICHE} was removed, but Windows has not restarted since. Restart Windows, then run this installation again."
LangString A_FINIR ${LANG_FRENCH} "${AFFICHE} a été désinstallé, mais Windows n'a pas redémarré depuis. Redémarrer Windows, puis relancer cette installation."
LangString MENU ${LANG_ENGLISH} "Unlock with ReiserFS"
LangString MENU ${LANG_FRENCH} "Déverrouiller avec ReiserFS"
LangString RETIRE ${LANG_ENGLISH} "${AFFICHE} is removed. The driver stays in memory until Windows restarts."
LangString RETIRE ${LANG_FRENCH} "${AFFICHE} est désinstallé. Le driver reste en mémoire jusqu'au redémarrage de Windows."
LangString TACHE_ECHEC ${LANG_ENGLISH} "The automatic optimization task could not be created (code $0). The rest is installed."
LangString TACHE_ECHEC ${LANG_FRENCH} "La tâche d'optimisation automatique n'a pas pu être créée (code $0). Le reste est installé."
LangString ALERTE_ECHEC ${LANG_ENGLISH} "The task that reports damaged disks at logon could not be created (code $0). The rest is installed."
LangString ALERTE_ECHEC ${LANG_FRENCH} "La tâche qui signale les disques abîmés à l'ouverture de session n'a pas pu être créée (code $0). Le reste est installé."
LangString VF_PRESENT ${LANG_ENGLISH} "VolFormat is already installed."
LangString VF_PRESENT ${LANG_FRENCH} "VolFormat est déjà installé."
LangString VF_COURS ${LANG_ENGLISH} "Downloading VolFormat..."
LangString VF_COURS ${LANG_FRENCH} "Téléchargement de VolFormat..."
LangString VF_FAIT ${LANG_ENGLISH} "VolFormat is installed."
LangString VF_FAIT ${LANG_FRENCH} "VolFormat est installé."
LangString VF_ANCIEN ${LANG_ENGLISH} "VolFormat $R4 was not updated ($2). It stays in place."
LangString VF_ANCIEN ${LANG_FRENCH} "VolFormat $R4 n'a pas été mis à jour ($2). Il reste en place."
LangString VF_ECHEC ${LANG_ENGLISH} "VolFormat was not installed ($2). The driver works without it. To add ReiserFS to VolFormat, run this installation again later."
LangString VF_ECHEC ${LANG_FRENCH} "VolFormat n'a pas été installé ($2). Le driver fonctionne sans lui. Pour ajouter ReiserFS à VolFormat, relancer cette installation plus tard."

!macro Preparer un
Function ${un}.onInit
    SetShellVarContext all
    SetRegView 64
    StrCpy $INSTDIR "$PROGRAMFILES64\${NOM}"
!if "${un}" == ""
!ifdef LANGUE           ; pour les essais : la fenetre dans une autre langue que celle de Windows
    StrCpy $LANGUAGE ${LANGUE}
!endif
    StrCpy $VeutVolFormat 1
    ${GetParameters} $0
    ClearErrors
    ${GetOptions} $0 "/NOVOLFORMAT" $1
    ${IfNot} ${Errors}
        StrCpy $VeutVolFormat 0
    ${EndIf}
    ${IfNot} ${IsNativeAMD64}
    ${OrIfNot} ${AtLeastWin10}
    ${OrIfNot} ${AtLeastBuild} 19041
        MessageBox MB_ICONSTOP "$(WINDOWS)" /SD IDOK
        SetErrorLevel 3
        Quit
    ${EndIf}
    ; Service retire mais encore en memoire : Windows l'effacera au redemarrage, meme si on le recree avant.
    ReadRegDWORD $0 HKLM "${SERVICE}" "DeleteFlag"
    ${If} $0 == 1
        MessageBox MB_ICONEXCLAMATION "$(A_FINIR)" /SD IDOK
        SetErrorLevel 3
        Quit
    ${EndIf}
    ; Service deja parti, mais fichiers a effacer au redemarrage : ceux qu'on ecrirait maintenant le seraient aussi.
    nsExec::Exec `"$WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "$$v = @((Get-Item 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager').GetValue('PendingFileRenameOperations')); for ($$i = 0; $$i -lt $$v.Count; $$i += 2) { if (-not $$v[$$i + 1] -and $$v[$$i] -match '\\(System32\\drivers\\rfsd\.sys|System32\\urfsd\.dll|rfsd\\(mkreiserfs|reiserfsck|rfsdopt|Uninstall)\.exe)$$') { exit 7 } }; exit 0"`
    Pop $0
    ${If} $0 == 7
        MessageBox MB_ICONEXCLAMATION "$(A_FINIR)" /SD IDOK
        SetErrorLevel 3
        Quit
    ${EndIf}
!endif
FunctionEnd
!macroend
!insertmacro Preparer ""
!insertmacro Preparer "un"

; Un lien souligne, en bleu, qui ouvre une page dans le navigateur
!macro Lien HAUT TEXTE OUVRE
    ${NSD_CreateLink} 12u ${HAUT} 250u 10u "${TEXTE}"
    Pop $0
    SendMessage $0 ${WM_SETFONT} $Souligne 0
    SetCtlColors $0 0x0066CC transparent
    ${NSD_OnClick} $0 ${OUVRE}
!macroend

Function Choix
    nsDialogs::Create 1018
    Pop $0
    ${If} $0 == "error"
        Abort
    ${EndIf}
    CreateFont $Souligne "$(^Font)" "$(^FontSize)" 400 /UNDERLINE
    ${NSD_CreateIcon} 0 0 20u 20u ""
    Pop $0
    ${NSD_SetIconFromInstaller} $0 $Icone
    ${NSD_CreateLabel} 25u 4u 240u 12u "$(CHOISIR)"
    Pop $0

    ${NSD_CreateCheckbox} 0 20u 100% 11u "$(PILOTE)"
    Pop $0
    ${NSD_Check} $0
    EnableWindow $0 0
    !insertmacro Lien 31u "$(PILOTE_DOC)" OuvrePilote

    ${NSD_CreateCheckbox} 0 43u 100% 11u "$(VF_CASE)"
    Pop $Case
    ${If} $VeutVolFormat == 1
        ${NSD_Check} $Case
    ${EndIf}
    ${NSD_CreateLabel} 12u 55u 254u 64u "$(VF_TEXTE)"
    Pop $0
    !insertmacro Lien 120u "$(VF_DOC)" OuvreVolFormat

    GetDlgItem $0 $HWNDPARENT 1
    SendMessage $0 ${WM_SETTEXT} 0 "STR:$(^InstallBtn)"
    nsDialogs::Show
    ${NSD_FreeIcon} $Icone
FunctionEnd

Function ChoixFait
    ${NSD_GetState} $Case $0
    ${If} $0 == ${BST_CHECKED}
        StrCpy $VeutVolFormat 1
    ${Else}
        StrCpy $VeutVolFormat 0
    ${EndIf}
FunctionEnd

Function OuvrePilote
    Pop $0
    ExecShell "open" "$(PILOTE_LIEN)"
FunctionEnd

Function OuvreVolFormat
    Pop $0
    ExecShell "open" "$(VF_LIEN)"
FunctionEnd

; Un fichier utilise ne peut pas etre remplace, mais il peut etre renomme : il part au redemarrage.
!macro Ecarter FICHIER
    Delete "${FICHIER}"
    ${If} ${FileExists} "${FICHIER}"
        GetTempFileName $0 "$INSTDIR"
        Delete $0
        Rename "${FICHIER}" $0
        Delete /REBOOTOK $0
    ${EndIf}
!macroend

; rundll32 cherche de lui-meme UnlockW, en Unicode, a partir de "Unlock".
!macro Menu RACINE CLE SUITE
    WriteRegStr ${RACINE} "${CLE}" "MUIVerb" "$(MENU)"
    WriteRegStr ${RACINE} "${CLE}" "Icon" "$INSTDIR\Uninstall.exe,0"
    WriteRegStr ${RACINE} "${CLE}" "HasLUAShield" ""
    WriteRegStr ${RACINE} "${CLE}\command" "" '"$WINDIR\System32\rundll32.exe" "$WINDIR\System32\urfsd.dll",Unlock${SUITE}'
!macroend

; ACTION pour chaque utilisateur dont la session est ouverte ; $R6 : sa partie du registre
!macro PourChacun ACTION
    StrCpy $R5 0
    ${Do}
        EnumRegKey $R6 HKU "" $R5
        ${If} $R6 == ""
            ${Break}
        ${EndIf}
        IntOp $R5 $R5 + 1
        StrCpy $R7 $R6 6
        StrCpy $R8 $R6 "" -8
        ${If} $R8 == "_Classes"
            ${If} $R7 == "S-1-5-"
            ${OrIf} $R7 == "S-1-12"
                !insertmacro ${ACTION}
            ${EndIf}
        ${EndIf}
    ${Loop}
!macroend
!macro PoserMenu
    !insertmacro Menu HKU "$R6\${MENU_PC}" ""
!macroend
; Les cles au-dessus partent si elles sont vides : c'est nous qui les avions faites.
!macro RetirerMenu
    DeleteRegKey HKU "$R6\${MENU_PC}"
    DeleteRegKey /ifempty HKU "$R6\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell"
    DeleteRegKey /ifempty HKU "$R6\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}"
!macroend

!macro RetirerFormat
    DeleteRegKey HKLM "${FORMATS}\ReiserFS"
    DeleteRegKey /ifempty HKLM "${FORMATS}"
    DeleteRegKey /ifempty HKLM "Software\VolFormat"
!macroend

Section
    SetOutPath $INSTDIR
    ${DisableX64FSRedirection}
    ; Le meme driver deja en place reste tel quel : une reinstallation ne demande pas de redemarrer.
    InitPluginsDir
    File "/oname=$PLUGINSDIR\rfsd.sys" "${SYS}"
    nsExec::Exec '"$WINDIR\System32\fc.exe" /b "$PLUGINSDIR\rfsd.sys" "$WINDIR\System32\drivers\rfsd.sys"'
    Pop $R1     ; 0 : identique
    ${If} $R1 != 0
        !insertmacro Ecarter "$WINDIR\System32\drivers\rfsd.sys"
    ${EndIf}
    !insertmacro Ecarter "$WINDIR\System32\urfsd.dll"
    ClearErrors
    File "${OUTILS}\mkreiserfs.exe"
    File "${OUTILS}\reiserfsck.exe"
    File "${OUTILS}\rfsdopt.exe"
    File /oname=COPYING.txt "..\..\COPYING.TXT"
    File /oname=LICENSE-VolFormat.txt "..\volformat\LICENSE.txt"
    File /oname=README-reiserfsprogs.txt "..\reiserfsprogs\README"     ; licence des outils
    File /oname=CREDITS-reiserfsprogs.txt "..\reiserfsprogs\CREDITS"
    File /oname=LICENSE-Argon2.txt "..\argon2\LICENSE"
    File /oname=$WINDIR\System32\urfsd.dll "${OUTILS}\urfsd.dll"
    ${If} $R1 != 0
        File /oname=$WINDIR\System32\drivers\rfsd.sys "${SYS}"
    ${EndIf}
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    ${If} ${Errors}
        SetErrorLevel 3
        Abort "$(FICHIERS)"
    ${EndIf}

    WriteRegStr HKLM "Software\${NOM}" "Dossier" "$INSTDIR"
    WriteRegStr HKLM "${DESINST}" "DisplayName" "${AFFICHE}"
    WriteRegStr HKLM "${DESINST}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "${DESINST}" "DisplayIcon" "$INSTDIR\Uninstall.exe"      ; son icone est UninstallIcon
    WriteRegStr HKLM "${DESINST}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "${DESINST}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKLM "${DESINST}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKLM "${DESINST}" "NoModify" 1
    WriteRegDWORD HKLM "${DESINST}" "NoRepair" 1

    ; Pour chkdsk, par l'uraw.dll de VolFormat, que nous n'installons et ne modifions jamais. Meme sans VolFormat,
    ; qui peut etre installe plus tard : la cle est sans effet en attendant.
    WriteRegStr HKLM "${VERIFS}\ReiserFS" "Library" "$WINDIR\System32\urfsd.dll"
    WriteRegStr HKLM "${VERIFS}\ReiserFS" "Signatures" "${MARQUES}"

    ; Pour "defrag X:", par le defrag.com de VolFormat, que nous n'installons pas non plus ; voir volformat/volopt.h.
    WriteRegStr HKLM "${VERIFS}\ReiserFS" "OptimizeProgram" "$INSTDIR\rfsdopt.exe"
    WriteRegStr HKLM "${VERIFS}\ReiserFS" "OptimizeArguments" "%1 /O"
    WriteRegStr HKLM "${VERIFS}\ReiserFS" "OptimizeAnalyze" "%1 /A"
    WriteRegStr HKLM "${VERIFS}\ReiserFS" "OptimizeDefrag" "%1 /D"
    WriteRegStr HKLM "${VERIFS}\ReiserFS" "OptimizeTrim" "%1 /L"

    !insertmacro Menu HKLM "${MENU_DISQUE}" " %1"
    !insertmacro PourChacun PoserMenu

    ; ReiserFS n'est ajoute a VolFormat que si VolFormat est la.
    Call VolFormat
    ${If} $2 == ""
        WriteRegStr HKLM "${FORMATS}\ReiserFS" "Library" "$WINDIR\System32\urfsd.dll"
        WriteRegStr HKLM "${FORMATS}\ReiserFS" "BlockSizes" "4096"
        WriteRegDWORD HKLM "${FORMATS}\ReiserFS" "LabelMax" 16
        WriteRegStr HKLM "${FORMATS}\ReiserFS" "Description" "For Linux systems that still use ReiserFS (version 3). Recent Linux kernels no longer read it. Windows needs ReiserFS for Windows. Up to 16 characters for the name."
        WriteRegStr HKLM "${FORMATS}\ReiserFS" "Description-fr" "Pour les systèmes Linux qui utilisent encore ReiserFS (version 3). Les noyaux Linux récents ne le lisent plus. Windows a besoin de ReiserFS for Windows. Nom de 16 caractères au plus."
    ${Else}
        !insertmacro RetirerFormat
        ${If} $VeutVolFormat == 1
            DetailPrint "$(VF_ECHEC)"
        ${EndIf}
    ${EndIf}

    ; Comme la tache ScheduledDefrag de Windows, qui laisse les volumes ReiserFS de cote.
    File "/oname=$PLUGINSDIR\optimisation.xml" "optimisation.xml"
    nsExec::Exec '"$WINDIR\System32\schtasks.exe" /Create /F /TN "${TACHE}" /XML "$PLUGINSDIR\optimisation.xml"'
    Pop $0
    ${If} $0 != 0
        DetailPrint "$(TACHE_ECHEC)"
    ${EndIf}

    ; Un disque abime deja branche a l'ouverture d'une session : Windows n'en dit rien si on ne le lui demande pas.
    File "/oname=$PLUGINSDIR\alerte.xml" "alerte.xml"
    nsExec::Exec '"$WINDIR\System32\schtasks.exe" /Create /F /TN "${ALERTE}" /XML "$PLUGINSDIR\alerte.xml"'
    Pop $0
    ${If} $0 != 0
        DetailPrint "$(ALERTE_ECHEC)"
    ${EndIf}

    ; Le texte des evenements du driver dans le journal Systeme est celui de Windows.
    WriteRegExpandStr HKLM "${JOURNAL}" "EventMessageFile" "%SystemRoot%\System32\IoLogMsg.dll"
    WriteRegDWORD HKLM "${JOURNAL}" "TypesSupported" 7

    ; Demarrage avec Windows : les volumes ReiserFS sont alors reconnus des le branchement.
    nsExec::Exec '"$WINDIR\System32\sc.exe" create ${NOM} type= filesys start= system error= normal group= "File System" binPath= \SystemRoot\System32\drivers\rfsd.sys DisplayName= "${AFFICHE}"'
    Pop $0
    ; Lecture et ecriture des l'installation. Une valeur deja la est un choix de l'utilisateur : elle reste.
    StrCpy $R2 0
    ClearErrors
    ReadRegDWORD $0 HKLM "${SERVICE}\Parameters" "WritingSupport"
    ${If} ${Errors}
        WriteRegDWORD HKLM "${SERVICE}\Parameters" "WritingSupport" 1
        StrCpy $R2 1
    ${EndIf}
    nsExec::Exec '"$WINDIR\System32\sc.exe" start ${NOM}'
    Pop $1
    ${If} $1 == 0       ; les volumes deja branches
        nsExec::Exec '"$INSTDIR\rfsdopt.exe" /MOUNT'
        Pop $R3
    ${EndIf}
    ${EnableX64FSRedirection}
    ${If} $1 == 1056      ; il tournait deja
    ${AndIf} "$R1$R2" != "00"
        StrCpy $R3 1
    ${ElseIf} $1 != 0
        StrCpy $R3 0
    ${EndIf}
    ${If} $1 == 0
    ${OrIf} $1 == 1056
        ${If} $R3 != 0
            DetailPrint "$(REDEMARRER)"
            MessageBox MB_ICONINFORMATION "$(REDEMARRER)" /SD IDOK
            SetErrorLevel 3010
        ${EndIf}
    ${ElseIf} $1 == 577     ; ERROR_INVALID_IMAGE_HASH
        StrCpy $3 ""
        ReadRegDWORD $0 HKLM "SYSTEM\CurrentControlSet\Control\SecureBoot\State" "UEFISecureBootEnabled"
        ${If} $0 == 1
            StrCpy $3 "$(SECUREBOOT)"
        ${EndIf}
        DetailPrint "$(DEMARRAGE)"
        MessageBox MB_ICONEXCLAMATION "$(SIGNATURE)" /SD IDOK
        SetErrorLevel 4
    ${Else}
        DetailPrint "$(DEMARRAGE)"
        MessageBox MB_ICONEXCLAMATION "$(DEMARRAGE)" /SD IDOK
        SetErrorLevel 4
    ${EndIf}
SectionEnd

; Le fichier reste dans Program Files, ou seul un administrateur peut ecrire : personne ne peut
; le remplacer entre la verification et le lancement.
; Une version plus recente reste en place. Si une ancienne ne peut pas etre remplacee, elle reste et sert.
; Case decochee : rien n'est telecharge, et un VolFormat deja la reste tel quel.
; Rend $2 vide si VolFormat est installe, sinon la raison.
Function VolFormat
    StrCpy $2 ""
    ReadRegStr $R4 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VolFormat" "DisplayVersion"
    ${If} $VeutVolFormat != 1
        ${If} $R4 == ""
            StrCpy $2 "-"
        ${EndIf}
        Return
    ${EndIf}
    ${If} $R4 != ""
        ${VersionCompare} "$R4" "${VF_VERSION}" $0
        ${If} $0 != 2       ; 2 : $R4 est plus ancienne
            DetailPrint "$(VF_PRESENT)"
            Return
        ${EndIf}
    ${EndIf}
    DetailPrint "$(VF_COURS)"
    StrCpy $R0 "$INSTDIR\VolFormat-setup.exe"
    Delete $R0
    nsExec::Exec '"$WINDIR\System32\curl.exe" --fail --silent --location --proto =https --proto-redir =https --connect-timeout 15 --max-time 120 --max-filesize 20000000 --output "$R0" "${VF_ADRESSE}"'
    Pop $0
    ${If} $0 != 0
        StrCpy $2 "curl $0"
        Goto echec
    ${EndIf}
    nsExec::Exec '"$WINDIR\System32\cmd.exe" /d /c ""$WINDIR\System32\certutil.exe" -hashfile "$R0" SHA256 | "$WINDIR\System32\findstr.exe" /i /x ${VF_SHA256}"'
    Pop $0
    ${If} $0 != 0
        StrCpy $2 "SHA-256"
        Goto echec
    ${EndIf}
    ClearErrors
    ExecWait '"$R0" /S' $0
    ${If} ${Errors}
        StrCpy $0 "-"
    ${EndIf}
    ${If} $0 != 0
        StrCpy $2 "setup $0"
        Goto echec
    ${EndIf}
    Delete $R0
    DetailPrint "$(VF_FAIT)"
    Return
echec:
    Delete $R0
    ${If} $R4 != ""
        DetailPrint "$(VF_ANCIEN)"
        StrCpy $2 ""
    ${EndIf}
FunctionEnd

; VolFormat reste : d'autres drivers peuvent s'en servir.
Section "Uninstall"
    ${DisableX64FSRedirection}
    nsExec::Exec '"$WINDIR\System32\schtasks.exe" /End /TN "${TACHE}"'
    Pop $0
    nsExec::Exec '"$WINDIR\System32\schtasks.exe" /Delete /F /TN "${TACHE}"'
    Pop $0
    nsExec::Exec '"$WINDIR\System32\schtasks.exe" /End /TN "${ALERTE}"'
    Pop $0
    nsExec::Exec '"$WINDIR\System32\schtasks.exe" /Delete /F /TN "${ALERTE}"'
    Pop $0
    ; Le dossier de la tache, s'il est vide : schtasks le laisse.
    nsExec::Exec '"$WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "$$s = New-Object -ComObject Schedule.Service; $$s.Connect(); $$s.GetFolder($\'\$\').DeleteFolder($\'ReiserFS for Windows$\', 0)"'
    Pop $0
    nsExec::Exec '"$WINDIR\System32\sc.exe" delete ${NOM}'
    Pop $0
    !insertmacro Ecarter "$WINDIR\System32\drivers\rfsd.sys"
    !insertmacro Ecarter "$WINDIR\System32\urfsd.dll"
    ${EnableX64FSRedirection}
    Delete "$INSTDIR\mkreiserfs.exe"
    Delete "$INSTDIR\reiserfsck.exe"
    Delete "$INSTDIR\rfsdopt.exe"
    Delete "$INSTDIR\COPYING.txt"
    Delete "$INSTDIR\LICENSE-VolFormat.txt"
    Delete "$INSTDIR\LICENSE-Argon2.txt"
    Delete "$INSTDIR\README-reiserfsprogs.txt"
    Delete "$INSTDIR\CREDITS-reiserfsprogs.txt"
    Delete "$INSTDIR\Uninstall.exe"
    ${If} ${FileExists} "$INSTDIR\*.tmp"
        RMDir /REBOOTOK "$INSTDIR"      ; il garde l'ancien driver, encore en memoire
    ${Else}
        RMDir "$INSTDIR"
    ${EndIf}
    ; Seulement nos cles : celles des autres drivers restent.
    DeleteRegKey HKLM "${VERIFS}\ReiserFS"
    DeleteRegKey /ifempty HKLM "${VERIFS}"
    !insertmacro RetirerFormat
    DeleteRegKey HKLM "${MENU_DISQUE}"
    !insertmacro PourChacun RetirerMenu
    DeleteRegKey HKLM "Software\${NOM}"
    DeleteRegKey HKLM "${DESINST}"
    DeleteRegKey HKLM "${JOURNAL}"
    ReadRegDWORD $0 HKLM "${SERVICE}" "DeleteFlag"
    ${If} $0 == 1
        DetailPrint "$(RETIRE)"
        MessageBox MB_ICONINFORMATION "$(RETIRE)" /SD IDOK
    ${EndIf}
SectionEnd
