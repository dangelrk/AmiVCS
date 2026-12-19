# Workbench-Icons der Installationsschublade (make dist-amiga), Format
# siehe core/tools/mkicon.py. Positionen: Mitte des Icons minus 18.
.                          drawer  drawer    win=60,30,500,220
Install-AmiVCS             project install   tool=Installer tt=APPNAME=AmiVCS tt=MINUSER=AVERAGE tt=DEFUSER=AVERAGE pos=62,6
Uninstall-AmiVCS           project uninstall tool=C:IconX tt=WINDOW=CON:0/20/640/200/Uninstall-AmiVCS/CLOSE/WAIT pos=222,6
ReadMe                     project doc       tool=SYS:Utilities/MultiView pos=372,6
Docs                       drawer  drawer    win=80,50,420,100 pos=42,70
C                          drawer  drawer    win=80,50,300,100 pos=132,70
Examples                   drawer  drawer    win=80,50,300,100 pos=222,70
Server                     drawer  drawer    win=80,50,360,100 pos=322,70
LICENSE                    project doc       tool=SYS:Utilities/MultiView pos=42,132
THIRD-PARTY-NOTICES        project doc       tool=SYS:Utilities/MultiView pos=192,132
Install-AmiVCS.shell       project doc       tool=C:IconX tt=WINDOW=CON:0/20/640/300/Install-AmiVCS/CLOSE/WAIT pos=362,132

Docs/AmiVCS.guide          project guide     tool=SYS:Utilities/MultiView pos=40,6
Docs/AmiVCS_english.guide project guide tool=SYS:Utilities/MultiView pos=232,6
C/AmiVCSConfig             tool    prefs-vcs     stack=65536 pos=72,6
Examples/config.example    project doc       tool=SYS:Utilities/MultiView pos=82,6
Server/ReadMe              project doc       tool=SYS:Utilities/MultiView pos=62,6

# Dieselben Programm-Icons fuer 640x512 und in Farbe (icon.library ab
# OS 3.5) zum Austauschen; die normalen oben sind fuer 640x256
Icons/640x512/AmiVCSConfig          tool prefs-vcs:full solo stack=65536 pos=52,6
Icons/RTG/AmiVCSConfig          tool prefs-vcs:rtg solo stack=65536 pos=52,6
Icons/640x512              drawer  drawer    win=80,50,220,100 pos=62,6
Icons/RTG                  drawer  drawer    win=80,50,220,100 pos=172,6
Icons                      drawer  drawer    win=80,50,300,100 pos=412,70
