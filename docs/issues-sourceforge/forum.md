# SourceForge forum / Forum SourceForge

## Are you settled in yet? LOL!!

### dunbar, 2007-10-09

> Personally would LOVE to have this driver. NTFS will never get put on my external HDD, and EXT3 support is not ready for XP64 bit. Willing to try it or possibly follow a test plan.... nudge nudge nudge....

## New version is here

### fojtik, 2009-01-16

> Somebody decided to update this driver to get it working under XP and Vista:
> 
> http://www.acc.umu.se/~bosse/

## The latest maintained release

### branten, 2015-10-03

> The latest maintained release is available from http://www.acc.umu.se/~bosse/
> 
> A signed version is available.

## Windows XP crashes

### sleepkreep, 2005-08-13

> I was very excited about finding this since my hard drive containing kubuntu fried today.  The Windows partition seems to be OK though.  However I can't access my second hard drive with all my home directories.  So, no music or any other media.  I tried this tool but shortly after starting the service the computer crashes and restarts.  I'm guessing Kernel panic? Windows is fully up-to-date. Any ideas?

### bflorat, 2005-08-16

> Same for me (XP SP2): I browse into the reiserfs drive and I  get a blue screen of the death :-{

### bszente, 2006-01-17

> Same for me too. XP Pro SP2, up to date. Actually the service starts. The drive appear with the directory structure, everything is fine, until I access a file.
> Blue death appears, when I want to access a file.

### gkiagia, 2006-05-15

> Me too. XP SP2 crashes with a BSOD when I access my home directory.

### nminshew, 2006-07-30

> I'm also having this problem with XP SP2.  I'm assuming at this point that this driver does not support SP2 yet.  According to the news page, the developer has been away from the project for about a year.  Hopefully he will have time to work on the project again soon, because this has the potential of being an extremely useful tool.

### wb-, 2006-10-31

> A copy of the BSOD can be found here: http://www.xs4all.nl/~wbon/IMG_1141.JPG
> I do get it with the v1 driver and the pre release of v2.
> 
> I use WinXP SP2 and get the BSOD after opening the partition (by double clicking on it). 
> With the v1 driver I see my folders for like a second and that the BSOD shows his evil blue.
> With the pre release v2 driver I dont even see the folders, I do get the BSOD immediately.
> 
> If you need more testing, please let me know.
> 
> wb

### tehnik, 2007-08-12

> I tried to install the latest available version (ReiserDriver.pre-release.v2) on Windows XP SP2. It turned out that I had already tested it. It shows directory structure quite well but any atempt to read a file causes an immediate system rebooting, no BSOD is shown. That is why I use a command line tool to access reiserfs partitions.

## Dead?

### sbnet, 2007-01-18

> After looking at the thread below on Windows XP crashes, this was enough for me to not install. So, is this project dead? Doesn't look like any activity?

### tehnik, 2007-08-12

> I think the project is dead. I use rfstool to access reiserfs partitions. It is a command line tool and it works fine but it is not handy.

### mdenty, 2007-09-18

> Hi,
> 
> You can give a try to : Yareg
> 
> http://yareg.akucom.de/
> 
> ReiserDriver was a promising project, too bad.
> 
> --Marc

### fojtik, 2009-01-16

> http://www.acc.umu.se/~bosse/

## inf hack

### wolfstar359, 2007-07-27

> ConvRegToInf http://www.paraglidernc.com/utilities/utilities.htm
> 
> 
> [Version]
> Signature= "$Windows NT$"
> 
> [DefaultInstall]
> Name="Reiser File Sytem Driver for Win32"
> Enable=1
> [DefaultInstall]
> 
> [DefaultUninstall.Services]
> DelService=rfsdfsd
> 
> 
> [SetupReg.AddReg]
> 0x4, "ControlSet001\Services\RfsdFsd","ErrorControl", 0x00000001
> 0x1, "ControlSet001\Services\RfsdFsd","Group","File System"
> 0x4, "ControlSet001\Services\RfsdFsd","Start", 0x00000003
> 0x4, "ControlSet001\Services\RfsdFsd","Type", 0x00000002
> 0x4, "ControlSet001\Services\RfsdFsd\Parameters","WritingSupport", 0x00000000
> 0x4, "ControlSet001\Services\RfsdFsd\Parameters","CheckingBitmap", 0x00000000
> 0x4, "ControlSet001\Services\RfsdFsd\Parameters","Ext3ForceWriting", 0x00000000
> 0x1, "ControlSet001\Services\RfsdFsd\Parameters","CodePage","default"
> 
> [InfFiles]
> rfsdfsd.inf
> 
> [Ext2FsFiles]
> rfsdfsd.sys
> 
> [rfsdfsd_Service_Inst]
> ServiceType=2
> StartType=1
> ErrorControl=1
> ServiceBinary=%12%\rfsdfsd.sys
> LoadOrderGroup=File System
> 
> [Strings]
> Provider=Authors Name Hear
> ProductDescr=rfsdfsd  for Windows XP
> /*******************************************************************************************
> 
> this file next has nothing to do with Reiserfs just provided me with items to canabilize for services add etc this file is yet unproven I just started building it to make it fast to add and it'd be a plus to have on a Bart Pe build disk. 
> 
> All I add is it seems to install quickly and fine , But 
> Since I deal more with System Admin/security I'm Quite lite on programing but good on tweeks from time to time. 
> I make no Warrintes or support use this inf (at) risk untill it is sufficintly proven.
> *******************************************************************************************\\**
> [Version]
> Signature="$Windows NT$"
> Provider="%Provider%"
> 
> 
> [DefaultInstall]
> CopyFiles=InfFiles,Ext2FsFiles,IfsDrvFiles,IfsCtrlFiles
> AddReg=RegUninst,RegExt2FsParams,RegIfsCtrl
> 
> [DefaultInstall.Services]
> AddService=Ext2fs,0x00000001,Ext2fs_Service_Inst
> AddService=IfsDrives,0x00000001,IfsDrives_Service_Inst
> 
> 
> [DefaultUninstall]                
> DelFiles=InfFiles,Ext2FsFiles,IfsDrvFiles,IfsCtrlFiles
> DelReg=DelRegUninst,DelRegExt2FsParams,DelRegIfsCtrl
> 
> [DefaultUninstall.Services]
> DelService=Ext2fs
> DelService=IfsDrives
> 
> 
> [EnableLargeFileInstall]
> AddReg=RegEnableLargeFile
> 
> [DisableLargeFileInstall]
> AddReg=RegDisableLargeFile
> 
> 
> [DestinationDirs]
> InfFiles=17
> Ext2FsFiles=12
> IfsDrvFiles=12
> IfsCtrlFiles=11
> 
> 
> [InfFiles]
> Ext2Ifs_for_NT4.inf,Nt4_Inst.inf,,0x00010000
> 
> [Ext2FsFiles]
> ext2fs.sys,Nt4_ext2fs.sys,,0x00010000
> 
> [IfsDrvFiles]
> IfsDrives.sys,Nt4_IfsDrives.sys,,0x00010000
> 
> [IfsCtrlFiles]
> IfsDrives.dll,,,0x00010000
> IfsDrives.cpl,,,0x00010000
> 
> 
> [SourceDisksNames]
> 1="Ext2 IFS Files"
> 
> [SourceDisksFiles]
> Nt4_ext2fs.sys=1
> Nt4_IfsDrives.sys=1
> IfsDrives.dll=1
> IfsDrives.cpl=1
> 
> [RegUninst]
> HKLM,"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ext2Ifs_for_NT4","DisplayName",0x00000000,"%ProductDescr%"
> HKLM,"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ext2Ifs_for_NT4","UninstallString",0x00000000,"RunDll32 setupapi.dll,InstallHinfSection DefaultUninstall 130 Ext2Ifs_for_NT4.inf"
> 
> [DelRegUninst]
> HKLM,"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ext2Ifs_for_NT4"
> 
> [RegExt2FsParams]
> HKLM,"SYSTEM\CurrentControlSet\Services\Ext2fs\Parameters","TriggerLargeFileFeature",0x00010001,0x00000001
> HKLM,"SYSTEM\CurrentControlSet\Services\Ext2fs\Parameters","DisableLastAccessUpdate",0x00010001,0x00000000
> 
> [DelRegExt2FsParams]
> HKLM,"SYSTEM\CurrentControlSet\Services\Ext2fs\Parameters"
> 
> [RegEnableLargeFile]
> HKLM,"SYSTEM\CurrentControlSet\Services\Ext2fs\Parameters","TriggerLargeFileFeature",0x00010001,0x00000001
> 
> [RegDisableLargeFile]
> HKLM,"SYSTEM\CurrentControlSet\Services\Ext2fs\Parameters","TriggerLargeFileFeature",0x00010001,0x00000000
> 
> [RegIfsCtrl]
> HKCR,"IfsDrives.Control.1",,0x00000000,"IfsDrivesCtrl Class"
> HKCR,"IfsDrives.Control.1\CLSID",,0x00000000,"{6E04972F-B620-4D7A-9E34-3C8055AA52A5}"
> HKCR,"IfsDrives.Control",,0x00000000,"IfsDrivesCtrl Class"
> HKCR,"IfsDrives.Control\CLSID",,0x00000000,"{6E04972F-B620-4D7A-9E34-3C8055AA52A5}"
> HKCR,"IfsDrives.Control\CurVer",,0x00000000,"IfsDrives.Control.1"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}",,0x00000000,"IfsDrivesCtrl Class"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\ProgID",,0x00000000,"IfsDrives.Control.1"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\VersionIndependentProgID",,0x00000000,"IfsDrives.Control"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\Programmable",,0x00000010,
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\InprocServer32",,0x00000000,"%11%\IfsDrives.dll"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\InprocServer32","ThreadingModel",0x00000000,"Apartment"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\Control",,0x00000010,
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\ToolboxBitmap32",,0x00000000,"%11%\IfsDrives.dll, 101"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\MiscStatus",,0x00000000,"0"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\MiscStatus\1",,0x00000000,"131473"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\TypeLib",,0x00000000,"{DD252E81-3813-4412-83FE-3E44CC16B1F5}"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}\Version",,0x00000000,"1.0"
> 
> [DelRegIfsCtrl]
> HKCR,"IfsDrives.Control.1"
> HKCR,"IfsDrives.Control"
> HKCR,"CLSID\\{6E04972F-B620-4D7A-9E34-3C8055AA52A5}"
> 
> 
> [Ext2fs_Service_Inst]
> ServiceType=2
> StartType=1
> ErrorControl=1
> ServiceBinary=%12%\ext2fs.sys
> LoadOrderGroup=File System
> 
> [IfsDrives_Service_Inst]
> ServiceType=1
> StartType=1
> ErrorControl=1
> ServiceBinary=%12%\IfsDrives.sys
> LoadOrderGroup=Extended base
> 
> 
> [Strings]
> Provider=Stephan Schreiber
> ProductDescr=Ext2 IFS 1.10c for Windows NT4.0

### wolfstar359, 2007-07-27

> [Version]
> Signature= "$Windows NT$"
> 
> [DefaultInstall]
> Name="Reiser File Sytem Driver for Win32"
> Enable=1
> [DefaultInstall]
> AddService=rfsdfsd
> [DefaultUninstall.Services]
> DelService=rfsdfsd
> 
> 
> [SetupReg.AddReg]
> 0x4, "ControlSet001\Services\RfsdFsd","ErrorControl", 0x00000001
> 0x1, "ControlSet001\Services\RfsdFsd","Group","File System"
> 0x4, "ControlSet001\Services\RfsdFsd","Start", 0x00000003
> 0x4, "ControlSet001\Services\RfsdFsd","Type", 0x00000002
> 0x4, "ControlSet001\Services\RfsdFsd\Parameters","WritingSupport", 0x00000000
> 0x4, "ControlSet001\Services\RfsdFsd\Parameters","CheckingBitmap", 0x00000000
> 0x4, "ControlSet001\Services\RfsdFsd\Parameters","Ext3ForceWriting", 0x00000000
> 0x1, "ControlSet001\Services\RfsdFsd\Parameters","CodePage","default"
> 
> [InfFiles]
> rfsdfsd.inf
> 
> [rfsdfsdFiles]
> rfsdfsd.sys
> 
> [rfsdfsd_Service_Inst]
> ServiceType=2
> StartType=1
> ErrorControl=1
> ServiceBinary=%12%\rfsdfsd.sys
> LoadOrderGroup=File System
> 
> [Strings]
> Provider=Authors Name Hear
> ProductDescr=rfsdfsd  for Windows XP

### internet-uzver, 2010-08-01

> I'm using Win 7 x64. I was install driver file,  
> and when i try to start driver: 
>     
>     net start rfsdfsd
> 
> i get driver loading error: system error 1275  
> driver loading was blocked

### thescenicroute, 2021-05-28

> Still testing it, but right-click properties; "you downloaded this driver..." check unblock...
> 
> Confirm
> 
> Too many ports
> 
> Confirm
> 
> Reboot
