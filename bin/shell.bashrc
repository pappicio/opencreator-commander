# OpenCreator Commander interactive shell: login profile and user settings first, then colors.
[ -f /etc/profile ] && . /etc/profile
for _oc_f in ~/.bash_profile ~/.bash_login ~/.profile; do
    if [ -f "$_oc_f" ]; then . "$_oc_f"; break; fi
done
unset _oc_f
[ -f ~/.bashrc ] && . ~/.bashrc
if [ "$(id -u)" = 0 ]; then _oc_user='\[\e[1;31m\]'; else _oc_user='\[\e[1;32m\]'; fi
PS1="$_oc_user"'\u@\h\[\e[0m\]:\[\e[1;34m\]\w\[\e[0m\]\$ '
unset _oc_user
# BusyBox ls cannot color by file type: use GNU ls when available.
_oc_ls=ls
if [ -x /opt/libexec/ls-coreutils ]; then _oc_ls=/opt/libexec/ls-coreutils; fi
# File type colors for GNU ls. Format: *.extension=color:
LS_COLORS='di=1;34:ln=1;36:or=1;31:mi=1;31:ex=1;32:pi=33;40:so=1;35;40:do=1;35;40:bd=1;33;40:cd=1;33;40:su=37;41:sg=30;43:ca=30;41:tw=30;42:ow=34;42:st=37;44:'
# Script
LS_COLORS="$LS_COLORS"'*.sh=33:*.bash=33:*.zsh=33:*.ash=33:*.ksh=33:*.csh=33:*.fish=33:*.py=33:*.pyw=33:*.pl=33:*.pm=33:*.rb=33:*.lua=33:*.tcl=33:*.awk=33:*.sed=33:*.php=33:*.js=33:*.mjs=33:*.cjs=33:*.ts=33:*.ps1=33:*.bat=33:*.cmd=33:*.service=33:*.init=33:'
# Source code
LS_COLORS="$LS_COLORS"'*.c=32:*.h=32:*.cc=32:*.cpp=32:*.cxx=32:*.hpp=32:*.hh=32:*.ino=32:*.s=32:*.asm=32:*.java=32:*.kt=32:*.go=32:*.rs=32:*.swift=32:*.m=32:*.cs=32:*.bas=32:*.b4a=32:*.b4j=32:*.html=32:*.htm=32:*.css=32:*.scss=32:*.jsx=32:*.tsx=32:*.vue=32:*.sql=32:*.patch=32:*.diff=32:*.cmake=32:*.mk=32:*.dts=32:*.dtsi=32:'
# 3D printing
LS_COLORS="$LS_COLORS"'*.gcode=1;33:*.gco=1;33:*.gc=1;33:*.nc=1;33:*.gx=1;33:*.3mf=1;33:*.stl=1;33:*.obj=1;33:*.step=1;33:*.stp=1;33:*.amf=1;33:*.scad=1;33:*.ufp=1;33:*.bgcode=1;33:'
# Archives and packages
LS_COLORS="$LS_COLORS"'*.tar=1;31:*.gz=1;31:*.tgz=1;31:*.zip=1;31:*.xz=1;31:*.txz=1;31:*.bz2=1;31:*.tbz=1;31:*.tbz2=1;31:*.bz=1;31:*.7z=1;31:*.rar=1;31:*.zst=1;31:*.tzst=1;31:*.lz=1;31:*.lzma=1;31:*.lz4=1;31:*.lzo=1;31:*.z=1;31:*.cab=1;31:*.cpio=1;31:*.ar=1;31:*.ipk=1;31:*.opk=1;31:*.deb=1;31:*.rpm=1;31:*.apk=1;31:*.jar=1;31:*.war=1;31:*.whl=1;31:'
# Binaries, firmware, images
LS_COLORS="$LS_COLORS"'*.bin=31:*.img=31:*.hex=31:*.elf=31:*.so=31:*.ko=31:*.a=31:*.o=31:*.dll=31:*.exe=31:*.msi=31:*.dtb=31:*.uimage=31:*.itb=31:*.rom=31:*.fw=31:*.swu=31:*.squashfs=31:*.sqfs=31:*.ext4=31:*.ubi=31:*.ubifs=31:*.jffs2=31:*.iso=31:*.dmg=31:*.dat=31:*.pyc=31:*.pyo=31:*.class=31:*.wasm=31:'
# Configuration and data
LS_COLORS="$LS_COLORS"'*.cfg=35:*.conf=35:*.cnf=35:*.config=35:*.ini=35:*.json=35:*.yaml=35:*.yml=35:*.toml=35:*.xml=35:*.env=35:*.properties=35:*.props=35:*.rules=35:*.lock=35:*.list=35:*.plist=35:*.desktop=35:*.csv=35:*.tsv=35:*.db=35:*.sqlite=35:*.sqlite3=35:*.pem=35:*.crt=35:*.cer=35:*.key=35:*.pub=35:'
# Logs and documents
LS_COLORS="$LS_COLORS"'*.log=36:*.txt=36:*.text=36:*.md=36:*.markdown=36:*.rst=36:*.pdf=36:*.doc=36:*.docx=36:*.odt=36:*.xls=36:*.xlsx=36:*.ods=36:*.ppt=36:*.pptx=36:*.odp=36:*.rtf=36:*.tex=36:'
# Images and video
LS_COLORS="$LS_COLORS"'*.png=1;35:*.jpg=1;35:*.jpeg=1;35:*.gif=1;35:*.bmp=1;35:*.webp=1;35:*.svg=1;35:*.ico=1;35:*.tif=1;35:*.tiff=1;35:*.heic=1;35:*.avif=1;35:*.raw=1;35:*.mp4=1;35:*.mkv=1;35:*.avi=1;35:*.mov=1;35:*.webm=1;35:*.mpg=1;35:*.mpeg=1;35:*.m4v=1;35:*.wmv=1;35:*.flv=1;35:*.h264=1;35:*.h265=1;35:*.mjpg=1;35:*.mjpeg=1;35:'
# Audio
LS_COLORS="$LS_COLORS"'*.mp3=35;1;3:*.wav=35;1;3:*.ogg=35;1;3:*.oga=35;1;3:*.flac=35;1;3:*.aac=35;1;3:*.m4a=35;1;3:*.opus=35;1;3:*.wma=35;1;3:*.mid=35;1;3:*.midi=35;1;3:'
# Fonts
LS_COLORS="$LS_COLORS"'*.ttf=37;1:*.otf=37;1:*.woff=37;1:*.woff2=37;1:*.eot=37;1:*.bdf=37;1:*.pcf=37;1:*.psf=37;1:'
# Backups and temporary files
LS_COLORS="$LS_COLORS"'*.bak=90:*.backup=90:*.old=90:*.orig=90:*.save=90:*.tmp=90:*.temp=90:*.swp=90:*.swo=90:*.part=90:*.partial=90:*.crdownload=90:*.cache=90:*.pid=90:*.dist=90:*.rej=90:'
# Common hidden files
LS_COLORS="$LS_COLORS"'*.bashrc=90:*.profile=90:*.bash_profile=90:*.bash_logout=90:*.bash_history=90:*.ash_history=90:*.sh_history=90:*.python_history=90:*.viminfo=90:*.vimrc=90:*.nanorc=90:*.inputrc=90:*.gitconfig=90:*.gitignore=90:*.gitattributes=90:*.gitmodules=90:*.dockerignore=90:*.editorconfig=90:*.wget-hsts=90:*.lesshst=90:*.rnd=90:'
# Backup files ending with "~"
LS_COLORS="$LS_COLORS"'*~=90:'
export LS_COLORS
alias ls="$_oc_ls --color=auto"
alias ll="$_oc_ls -alF --color=auto"
unset _oc_ls
if echo x | grep --color=auto x >/dev/null 2>&1; then alias grep='grep --color=auto'; fi
