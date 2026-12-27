
    This is a ReiserFs file system driver for Windows.
    Copyright (C) 1999-2020 Mark Piper, Matt Wu, Bo Brantén.
    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.
    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.
    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

    The GNU General Public License is also available from:
    http://www.gnu.org/copyleft/gpl.html

    Windows and Windows NT are either registered trademarks or trademarks of
    Microsoft Corporation in the United States and/or other countries.

    The rfsd driver was originally developed by Mark Piper based on Ext2fsd by
    Matt Wu and Romfsd by Bo Brantén. It has been updated to later versions of
    Windows by Bo Brantén.

    Mark Piper <markwpiper@users.sourceforge.net>
    Matt Wu <mattwu@163.com>
    Bo Brantén <bosse@acc.umu.se>

    Revision history:

    0.27 2020-05-18
      Corrected a few memory leaks found by the ReactOS project.

    0.26 2015-12-25
      Updated to pass all code analyzes in WDK 7.1.0.
      Can be compiled with Visual Studio Community 2015 and
      Windows Driver Kit (WDK) 10.
      The set file information request FilePositionInformation is now included
      in the read-only version of the driver.

    0.25.5 2009-11-01
      Fixed a bug that made the driver reference an IRP after it was completed,
      this error showed up on Windows 7 but it could happen on all versions of
      Windows.

    0.25.4 2009-10-23
      Fixed a bug in RfsdStringLength() that made the driver crash sometimes
      on the 64-bit version of Windows Vista.

    0.25.3 2009-04-19
      Can be compiled with the WDK.

    0.25.2 2008-09-15
      Fixed the two read bugs. (One of them was releated to the tail of a file,
      when tail packing is enabled in ReiserFS, witch is the default, the last
      part of the file is stored as one or two direct items and the driver
      didn't read the second one. The other bug was in RfsdReadInode() and
      caused an error in some cases and inefficiency in most cases)
      Changed some DbgPrint() and DbgBreakPoint() so they are only included in
      the debug version of the driver.

    0.25.1 2008-09-09
      Fixed the directory listing bug. (This bug apeared when the caller
      supplied buffer didn't fit all the information for a directory so that
      more than one query directory call was needed, when processing the first
      directory entry in the second (and consecutive) calls the filename length
      was misscalculated since information on the directory entry before wasn't
      saved between the calls)

    0.25 2008-09-05
      Fixed the BSOD on Windows XP SP2. (buffer overrun in RfsdBuildBDL2())
      Ported the code to 64-bit.

    Pre release 2. 2005-07-31
      Added support for large directories, and non-null terminated filenames.
      Fixed out-of-order blocks for large files, excessive BDL allocation, and
      bugchecks on directory change notification.

    Pre release 1. 2005-07-27
      First public release.
