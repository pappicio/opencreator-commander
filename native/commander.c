#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <pwd.h>
#include <shadow.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <crypt.h>
#include <dirent.h>
#include <grp.h>
#include <pthread.h>
#include <libgen.h>
#include <sys/fsuid.h>
#include <sys/ioctl.h>
#include <pty.h>
#include <math.h>
#include "oc_peer.h"

#define BASE "/usr/data/opencreator"
#define NAVI_DEFAULT "/usr/data/opencreator/klipper/config/.theme/navi.json"
#define MAX_FILE (4u * 1024u * 1024u)

static void die(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); exit(1);
}
static pthread_mutex_t log_mutex=PTHREAD_MUTEX_INITIALIZER;
static void log_message(const char *fmt,...){pthread_mutex_lock(&log_mutex);FILE*f=fopen("/tmp/opencreator-commander.log","a");if(f){time_t now=time(NULL);struct tm tm;localtime_r(&now,&tm);char stamp[32];strftime(stamp,sizeof stamp,"%Y-%m-%d %H:%M:%S",&tm);fprintf(f,"%s ",stamp);va_list ap;va_start(ap,fmt);vfprintf(f,fmt,ap);va_end(ap);fputc('\n',f);fclose(f);}pthread_mutex_unlock(&log_mutex);}
static char *read_file(const char *path, size_t *len) {
    FILE *f=fopen(path,"rb"); if(!f) return NULL;
    if(fseek(f,0,SEEK_END)){fclose(f);return NULL;} long n=ftell(f);
    if(n<0 || (unsigned long)n>MAX_FILE){fclose(f);errno=EFBIG;return NULL;}
    rewind(f); char *p=calloc((size_t)n+1,1); if(!p){fclose(f);return NULL;}
    size_t got=fread(p,1,(size_t)n,f); fclose(f); if(got!=(size_t)n){free(p);return NULL;}
    if(len) *len=got;
    return p;
}
static int mkdir_p(const char *path, mode_t mode) {
    char tmp[PATH_MAX]; if(strlen(path)>=sizeof tmp)return -1; strcpy(tmp,path);
    for(char *p=tmp+1;*p;p++)if(*p=='/'){*p=0;if(mkdir(tmp,mode)&&errno!=EEXIST)return -1;*p='/';}
    if(mkdir(tmp,mode)&&errno!=EEXIST)return -1;
    return 0;
}
static int copy_file(const char *src,const char *dst,mode_t mode) {
    int in=open(src,O_RDONLY);if(in<0)return -1;int out=open(dst,O_WRONLY|O_CREAT|O_EXCL,mode);if(out<0){close(in);return -1;}
    char b[16384];ssize_t n;int rc=0;while((n=read(in,b,sizeof b))>0){size_t off=0;while(off<(size_t)n){ssize_t w=write(out,b+off,(size_t)n-off);if(w<0){if(errno==EINTR)continue;rc=-1;break;}off+=(size_t)w;}if(rc)break;}if(n<0)rc=-1;close(in);if(fsync(out))rc=-1;close(out);if(rc)unlink(dst);return rc;
}
static int write_atomic(const char *path,const char *data,size_t n,mode_t mode) {
    char tmp[PATH_MAX]; if(snprintf(tmp,sizeof tmp,"%s.tmp-%ld-%lu",path,(long)getpid(),(unsigned long)pthread_self()) >= (int)sizeof tmp)return -1;
    int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC,mode); if(fd<0)return -1;
    size_t off=0; int rc=0; while(off<n){ssize_t k=write(fd,data+off,n-off);if(k<0){if(errno==EINTR)continue;rc=-1;break;}off+=(size_t)k;}
    if(!rc&&fchmod(fd,mode))rc=-1;
    if(!rc&&fsync(fd))rc=-1;
    if(close(fd))rc=-1;
    if(!rc&&rename(tmp,path))rc=-1;
    if(rc)unlink(tmp);
    return rc;
}
static int valid_utf8(const unsigned char *s,size_t n){size_t i=0;while(i<n){unsigned char c=s[i++];if(c<0x80)continue;if(c>=0xc2&&c<=0xdf){if(i>=n||(s[i]&0xc0)!=0x80)return 0;i++;continue;}if(c>=0xe0&&c<=0xef){if(i+1>=n)return 0;unsigned char a=s[i],b=s[i+1];if((b&0xc0)!=0x80)return 0;if(c==0xe0){if(a<0xa0||a>0xbf)return 0;}else if(c==0xed){if(a<0x80||a>0x9f)return 0;}else if((a&0xc0)!=0x80)return 0;i+=2;continue;}if(c>=0xf0&&c<=0xf4){if(i+2>=n)return 0;unsigned char a=s[i],b=s[i+1],d=s[i+2];if((b&0xc0)!=0x80||(d&0xc0)!=0x80)return 0;if(c==0xf0){if(a<0x90||a>0xbf)return 0;}else if(c==0xf4){if(a<0x80||a>0x8f)return 0;}else if((a&0xc0)!=0x80)return 0;i+=3;continue;}return 0;}return 1;}
static char *json_escape_n(const char *s,size_t len){size_t n=2;for(size_t i=0;i<len;i++){unsigned char c=(unsigned char)s[i];n+=(c=='"'||c=='\\'||c<32)?6:1;}char *o=malloc(n+1),*q=o;if(!o)return NULL;*q++='"';for(size_t i=0;i<len;i++){unsigned char c=(unsigned char)s[i];if(c=='"'||c=='\\'){*q++='\\';*q++=(char)c;}else if(c<32){sprintf(q,"\\u%04x",c);q+=6;}else *q++=(char)c;}*q++='"';*q=0;return o;}
static char *json_escape(const char *s){return json_escape_n(s,strlen(s));}
static int ipv4_literal(const char *s){struct in_addr a;return inet_pton(AF_INET,s,&a)==1;}
static int extract_host_port(const char *href,char *host,size_t hs,int *port) {
    const char *p=strstr(href,"://"); if(!p)return -1; p+=3; const char *end=strpbrk(p,"/?#"); if(!end)end=p+strlen(p);
    const char *colon=NULL; for(const char*q=p;q<end;q++)if(*q==':')colon=q;
    if(!colon || colon==p || colon+1>=end)return -1;
    size_t n=(size_t)(colon-p); if(n>=hs)return -1; memcpy(host,p,n);host[n]=0;
    char num[16]; n=(size_t)(end-colon-1);if(!n||n>=sizeof num)return -1;memcpy(num,colon+1,n);num[n]=0;
    char *ep;long v=strtol(num,&ep,10);if(*ep||v<1||v>65535)return -1;*port=(int)v;return 0;
}
/* Minimal structural JSON scanner: preserves unknown values while updating menu entries. */
struct span {size_t a,b; char *replacement;};
static void ws(const char*s,size_t *i){while(s[*i]&&isspace((unsigned char)s[*i]))(*i)++;}
static int string_end(const char*s,size_t *i){if(s[*i]!='"')return -1;(*i)++;while(s[*i]){if(s[*i]=='\\'){(*i)+=2;continue;}if(s[(*i)++]=='"')return 0;}return -1;}
static int value_end(const char*s,size_t *i){ws(s,i);char c=s[*i];if(c=='"')return string_end(s,i);if(c=='{'||c=='['){char close=c=='{'?'}':']';(*i)++;for(;;){ws(s,i);if(s[*i]==close){(*i)++;return 0;}if(!s[*i])return -1;if(c=='{'&&string_end(s,i))return -1;ws(s,i);if(c=='{'){if(s[(*i)++]!=':')return -1;}if(value_end(s,i))return -1;ws(s,i);if(s[*i]==','){(*i)++;continue;}if(s[*i]==close){(*i)++;return 0;}return -1;}}while(s[*i]&&!strchr(",]} \t\r\n",s[*i]))(*i)++;return 0;}
static int json_is_object(const char *s){if(!s)return 0;size_t i=0;ws(s,&i);if(s[i]!='{')return 0;if(value_end(s,&i))return 0;ws(s,&i);return s[i]==0;}
static int hex4(const char *p,unsigned *v){*v=0;for(int i=0;i<4;i++){if(!isxdigit((unsigned char)p[i]))return -1;*v=*v*16+(unsigned)(isdigit((unsigned char)p[i])?p[i]-'0':(p[i]|32)-'a'+10);}return 0;}
/* after a backslash-u: the UTF-8 bytes, 1 to 4 */
static size_t unescape_u(const char **pp,char *o){
    const char *p=*pp;unsigned v,w;
    if(hex4(p,&v)){*o='?';return 1;}
    p+=4;
    if(v>=0xD800&&v<0xDC00&&p[0]=='\\'&&p[1]=='u'&&!hex4(p+2,&w)&&w>=0xDC00&&w<0xE000){v=0x10000+((v-0xD800)<<10)+(w-0xDC00);p+=6;}
    *pp=p;
    if(!v||(v>=0xD800&&v<0xE000)){*o='?';return 1;}
    if(v<0x80){o[0]=(char)v;return 1;}
    if(v<0x800){o[0]=(char)(0xC0|v>>6);o[1]=(char)(0x80|(v&63));return 2;}
    if(v<0x10000){o[0]=(char)(0xE0|v>>12);o[1]=(char)(0x80|((v>>6)&63));o[2]=(char)(0x80|(v&63));return 3;}
    o[0]=(char)(0xF0|v>>18);o[1]=(char)(0x80|((v>>12)&63));o[2]=(char)(0x80|((v>>6)&63));o[3]=(char)(0x80|(v&63));return 4;
}
static int field_string(const char *obj,const char *key,char *out,size_t cap){char pat[96];snprintf(pat,sizeof pat,"\"%s\"",key);const char*p=strstr(obj,pat);if(!p)return -1;p=strchr(p,':');if(!p)return -1;p++;while(isspace((unsigned char)*p))p++;if(*p!='"')return -1;p++;size_t n=0;while(*p&&*p!='"'&&n+4<cap){if(*p=='\\'&&p[1]){p++;if(*p=='u'){p++;n+=unescape_u(&p,out+n);continue;}char c=*p++;out[n++]=c=='n'?'\n':c=='t'?'\t':c=='r'?'\r':c;}else out[n++]=*p++;}out[n]=0;return *p=='"'?0:-1;}
static int cmd_navi(int argc,char **argv){
    if(argc!=7)die("usage: commander navi add|remove TITLE PORT PATH ICON POSITION");
    const char *act=argv[1],*title=argv[2],*path=argv[4],*icon=argv[5];int port=atoi(argv[3]),position=atoi(argv[6]);if(port<1||port>65535)die("invalid port");
    char self[64];if(oc_peer_own(self,sizeof self))snprintf(self,sizeof self,"%s",OC_NAME_PRINTER);    /* by IP: no mDNS needed */
    const char *nav=getenv("NAVI");if(!nav||!*nav)nav=NAVI_DEFAULT;
    size_t len=0;char *src=read_file(nav,&len);if(!src){if(errno!=ENOENT)perror("read navi.json");src=strdup("[]");len=2;}else{size_t z=0;ws(src,&z);if(!src[z]){free(src);src=strdup("[]");len=2;}}
    size_t i=0;ws(src,&i);if(src[i++]!='[')die("navi.json is not a list");
    struct span spans[4096];size_t count=0,original_count=0;int present=0,changed=0;char out[ MAX_FILE+8192 ];size_t used=0;out[0]=0;
    while(1){ws(src,&i);if(src[i]==']'){i++;break;}if(!src[i]||count>=4096)die("invalid or oversized navi.json");size_t a=i;if(value_end(src,&i))die("invalid navi.json");size_t b=i;original_count++;
      char *obj=strndup(src+a,b-a);char host[256],itemtitle[512];int ip=0;int isobj=obj&&obj[0]=='{';
      char *replacement=NULL;
      if (isobj && field_string(obj, "href", itemtitle, sizeof itemtitle) == 0 &&
          extract_host_port(itemtitle, host, sizeof host, &ip) == 0 && ip == port) {
          present = 1;
          if ((ipv4_literal(host) || !strcmp(host, OC_NAME_PRINTER)) && strcmp(host, self)) {
              char *hp = strstr(obj, "\"href\"");
              if (hp) {
                  hp = strchr(hp, ':');
                  if (hp) {
                      hp++;
                      while (isspace((unsigned char)*hp)) hp++;
                      if (*hp == '\"') {
                          char *authority = strstr(hp + 1, "://");
                          if (authority) {
                              authority += 3;
                              char *hostend = strchr(authority, ':');
                              if (hostend && (size_t)(hostend - authority) == strlen(host)) {
                                  size_t pre = (size_t)(authority - obj);
                                  size_t post = strlen(hostend);
                                  replacement = malloc(pre + strlen(self) + post + 1);
                                  if (replacement) {
                                      memcpy(replacement, obj, pre);
                                      strcpy(replacement + pre, self);
                                      strcpy(replacement + pre + strlen(self), hostend);
                                      changed = 1;
                                  }
                              }
                          }
                      }
                  }
              }
          }
      }
      if(isobj&&field_string(obj,"title",itemtitle,sizeof itemtitle)==0&&!strcmp(itemtitle,title))present=1;
      int drop=0;if(!strcmp(act,"remove")&&isobj){char href[1024];if(field_string(obj,"href",href,sizeof href)==0&&extract_host_port(href,host,sizeof host,&ip)==0&&ip==port&&(!strcmp(host,OC_NAME_PRINTER)||!strcmp(host,self)))drop=1;}
      if(!drop){spans[count++]=(struct span){a,b,replacement};} else free(replacement);
      free(obj);ws(src,&i);if(src[i]==','){i++;continue;}if(src[i]==']'){i++;break;}die("invalid navi.json");
    }
    if(!strcmp(act,"add")){char parent[PATH_MAX];snprintf(parent,sizeof parent,"%s",nav);char *s1=strrchr(parent,'/');if(s1)*s1=0;char *s2=strrchr(parent,'/');if(s2)*s2=0;struct stat pst;if(stat(parent,&pst)||!S_ISDIR(pst.st_mode)){puts("Klipper config folder not found, menu entry skipped.");for(size_t k=0;k<count;k++)free(spans[k].replacement);free(src);return 0;}}
    if(!strcmp(act,"add")&&!present){if(count>=4096)die("too many menu entries");char href[1200];snprintf(href,sizeof href,"http://%s:%d%s",self,port,path);char *t=json_escape(title),*h=json_escape(href),*ic=json_escape(icon);if(!t||!h||!ic)die("out of memory");
      size_t a=strlen(src);(void)a; char item[2400];snprintf(item,sizeof item,"{\"title\":%s,\"href\":%s,\"target\":\"_blank\",\"icon\":%s,\"position\":%d}",t,h,ic,position);free(t);free(h);free(ic);
      if(used+strlen(item)+4>=sizeof out)die("navi.json too large");
      used+=(size_t)snprintf(out+used,sizeof(out)-used,"[");for(size_t k=0;k<count;k++){const char *v=spans[k].replacement?spans[k].replacement:src+spans[k].a;size_t vn=spans[k].replacement?strlen(v):spans[k].b-spans[k].a;used+=(size_t)snprintf(out+used,sizeof(out)-used,"%s%.*s",k?",":"",(int)vn,v);}used+=(size_t)snprintf(out+used,sizeof(out)-used,"%s%s]\n",count?",":"",item);changed=1;
    } else if(!strcmp(act,"remove")&&count*1u < 4096){for(size_t k=0;k<count;k++)if(spans[k].b-spans[k].a>0){} }
    if(!strcmp(act,"remove")&&original_count!=count)changed=1;
    if(changed&&!out[0]){used+=(size_t)snprintf(out+used,sizeof(out)-used,"[");for(size_t k=0;k<count;k++){const char *v=spans[k].replacement?spans[k].replacement:src+spans[k].a;size_t vn=spans[k].replacement?strlen(v):spans[k].b-spans[k].a;used+=(size_t)snprintf(out+used,sizeof(out)-used,"%s%.*s",k?",":"",(int)vn,v);}used+=(size_t)snprintf(out+used,sizeof(out)-used,"]\n");}
    if(changed){struct stat st;mode_t mode=0644;if(stat(nav,&st)==0)mode=st.st_mode&0777;char dir[PATH_MAX];snprintf(dir,sizeof dir,"%s",nav);char *slash=strrchr(dir,'/');if(slash){*slash=0;if(mkdir_p(dir,0755))die("cannot create menu directory: %s",strerror(errno));}char bak[PATH_MAX];time_t now=time(NULL);struct tm tm;localtime_r(&now,&tm);char stamp[32];strftime(stamp,sizeof stamp,"%Y%m%d-%H%M%S",&tm);snprintf(bak,sizeof bak,"%s.bak.%s",nav,stamp);if(access(nav,F_OK)==0)(void)copy_file(nav,bak,mode);if(write_atomic(nav,out,used,mode))perror("write navi.json");else puts(!strcmp(act,"remove")?"Menu entry removed":"Menu entry written");}
    else puts(present?"Menu entry already present":"Menu entry not found");
    for(size_t k=0;k<count;k++)free(spans[k].replacement);
    free(src);
    return 0;
}

static int valid_plugin_id(const char *s) {
    if (!s || !isalnum((unsigned char)s[0])) return 0;
    for (; *s; s++) if (!isalnum((unsigned char)*s) && *s!='_' && *s!='.' && *s!='-') return 0;
    return 1;
}
static void json_result(int ok, const char *output, int need_force) {
    char *e=json_escape(output?output:"");
    printf("{\"ok\":%s,\"output\":%s",ok?"true":"false",e?e:"\"\"");
    if(need_force) printf(",\"needForce\":true");
    puts("}"); free(e); exit(0);
}
/* children must not keep the listening socket (port 8088) or other sessions' fds */
static void close_inherited(void){for(int i=3;i<1024;i++)close(i);}
static int run_capture_mode(char *const argv[],int timeout,char *out,size_t cap,int quiet){FILE *tmp=tmpfile();if(!tmp)return -1;pid_t pid=fork();if(pid<0){fclose(tmp);return -1;}if(pid==0){setsid();int fd=fileno(tmp);dup2(fd,STDOUT_FILENO);if(quiet){int dnerr=open("/dev/null",O_WRONLY);if(dnerr>=0)dup2(dnerr,STDERR_FILENO);}else dup2(fd,STDERR_FILENO);int dn=open("/dev/null",O_RDONLY);if(dn>=0)dup2(dn,STDIN_FILENO);close_inherited();chdir("/");setenv("GIT_TERMINAL_PROMPT","0",1);setenv("PATH","/opt/bin:/opt/sbin:/usr/bin:/bin:/usr/sbin:/sbin",1);execvp(argv[0],argv);_exit(127);}int status=0,done=0;time_t start=time(NULL);while(time(NULL)-start<timeout){pid_t r=waitpid(pid,&status,WNOHANG);if(r==pid){done=1;break;}if(r<0&&errno!=EINTR)break;usleep(100000);}if(!done){kill(-pid,SIGKILL);waitpid(pid,&status,0);status=-1;}fflush(tmp);fseek(tmp,0,SEEK_END);long total=ftell(tmp);long limit=cap?(long)cap-1:0;if(total>limit)fseek(tmp,total-limit,SEEK_SET);else rewind(tmp);size_t n=fread(out,1,cap?cap-1:0,tmp);if(cap)out[n]=0;fclose(tmp);return status==-1?-1:(WIFEXITED(status)?WEXITSTATUS(status):128);}
static int run_capture(char *const argv[],int timeout,char *out,size_t cap){return run_capture_mode(argv,timeout,out,cap,0);}
static int run_capture_quiet(char *const argv[],int timeout,char *out,size_t cap){return run_capture_mode(argv,timeout,out,cap,1);}
static int moonraker_state(char *state,size_t cap) {
    int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return -1;
    struct timeval tv={3,0};setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(7125)};inet_pton(AF_INET,"127.0.0.1",&a.sin_addr);
    if(connect(fd,(struct sockaddr*)&a,sizeof a)){close(fd);return -1;}
    const char req[]="GET /printer/objects/query?print_stats HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";send(fd,req,sizeof(req)-1,0);
    char buf[8192];size_t n=0;ssize_t k;while(n<sizeof(buf)-1&&(k=recv(fd,buf+n,sizeof(buf)-1-n,0))>0)n+=(size_t)k;close(fd);buf[n]=0;
    char *status_space=strchr(buf,' ');
    if(strncmp(buf,"HTTP/1.",7)||!status_space||strncmp(status_space+1,"200",3))return -1;
    char *body=strstr(buf,"\r\n\r\n");
    if(!body)return -1;
    body+=4;char *p=strstr(body,"\"state\"");if(!p)return -1;p=strchr(p,':');if(!p)return -1;p++;while(isspace((unsigned char)*p))p++;if(*p!='\"')return -1;p++;char *e=strchr(p,'\"');if(!e)return -1;size_t z=(size_t)(e-p);if(z>=cap)return -1;memcpy(state,p,z);state[z]=0;return 0;
}
static int cmd_plugins_action(int argc,char **argv) {
    if(argc!=4)json_result(0,"Invalid parameters",0);
    const char *pid=argv[1],*action=argv[2];int force=!strcmp(argv[3],"1");
    const char *valid[]={"install","update","fix","remove","enable","disable","restart","logs"};int ok=0;
    for(size_t i=0;i<sizeof(valid)/sizeof(valid[0]);i++)if(!strcmp(action,valid[i]))ok=1;
    if(!ok)json_result(0,"Invalid action",0);
    if(!valid_plugin_id(pid))json_result(0,"Invalid ID",0);
    if(!strcmp(pid,"opencreator-commander")&&strcmp(action,"logs")&&strcmp(action,"update")&&strcmp(action,"fix"))json_result(0,"Commander has to be managed over SSH",0);
    char output[20001]={0};
    if(!strcmp(action,"logs")){char *av[]={"/opt/bin/oc-plugin","logs",(char*)pid,NULL};run_capture(av,15,output,sizeof output);json_result(1,*output?output:"No log",0);}
    int lock=open("/tmp/commander-plugins.lock",O_CREAT|O_WRONLY,0600);if(lock<0||flock(lock,LOCK_EX|LOCK_NB))json_result(0,"Another action is already running",0);
    char state[64];if(moonraker_state(state,sizeof state))state[0]=0;
    if(!strcmp(state,"printing")||!strcmp(state,"paused"))json_result(0,"Printing or paused: action blocked",0);
    if(!state[0]&&!force)json_result(0,"The state of the print cannot be read",1);
    if(!strcmp(pid,"opencreator-commander")){
        const char *cmd=!strcmp(action,"fix")?"git -C /usr/data/opencreator/plugins/opencreator-commander stash push -u && /opt/bin/oc-plugin update opencreator-commander":"/opt/bin/oc-plugin update opencreator-commander";
        char shellcmd[1024];snprintf(shellcmd,sizeof shellcmd,"sleep 3; %s; /opt/bin/oc-plugin start opencreator-commander",cmd);
        pid_t child=fork();if(child==0){setsid();int fd=open("/tmp/commander-selfupdate.log",O_WRONLY|O_CREAT|O_TRUNC,0644);if(fd>=0){dup2(fd,1);dup2(fd,2);}close_inherited();execl("/bin/sh","sh","-c",shellcmd,(char*)NULL);_exit(127);}
        json_result(1,"Update started. The page reloads in 60 seconds.\nLog: /tmp/commander-selfupdate.log",0);
    }
    char prefix[20001]="";if(!strcmp(action,"fix")){char *av[]={"git","-C",(char*)"/usr/data/opencreator/plugins/",(char*)"stash","push",NULL};/* use shell-free git -C path */char path[PATH_MAX];snprintf(path,sizeof path,"/usr/data/opencreator/plugins/%s",pid);av[2]=path;int rc=run_capture(av,60,output,sizeof output);if(rc)json_result(0,output,0);snprintf(prefix,sizeof prefix,"%s",output);action="update";}
    char *av[]={"/opt/bin/oc-plugin",(char*)action,(char*)pid,NULL};int rc=run_capture(av,900,output,sizeof output);
    char combined[40002];snprintf(combined,sizeof combined,"%s%s",prefix,output);json_result(rc==0,combined,0);return 0;
}


#define MAX_SESSIONS 128
#define MAX_REQUEST (512u*1024u*1024u)
struct session { char token[65], user[65]; time_t last; };
static struct session sessions[MAX_SESSIONS];
static pthread_mutex_t session_mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t fs_mutex=PTHREAD_MUTEX_INITIALIZER;
static int write_all_fd(int fd,const void *data,size_t n){const char*p=data;while(n){ssize_t k=write(fd,p,n);if(k<0){if(errno==EINTR)continue;if(errno==EAGAIN||errno==EWOULDBLOCK)return -2;return -1;}if(!k)return -1;p+=k;n-=(size_t)k;}return 0;}
static char *rfc5987_quote(const char *s){static const char safe[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-~/";size_t n=strlen(s),cap=n*3+1;char*out=malloc(cap);if(!out)return NULL;size_t j=0;for(size_t i=0;i<n;i++){unsigned char c=(unsigned char)s[i];if(strchr(safe,c))out[j++]=(char)c;else{static const char h[]="0123456789ABCDEF";out[j++]='%';out[j++]=h[c>>4];out[j++]=h[c&15];}}out[j]=0;return out;}
static int send_all(int fd,const void *data,size_t n){const char*p=data;while(n){ssize_t k=send(fd,p,n,MSG_NOSIGNAL);if(k<0){if(errno==EINTR)continue;return -1;}p+=k;n-=(size_t)k;}return 0;}
static void response(int fd,int status,const char *type,const void *body,size_t n,const char *extra){char h[2048];const char *reason=status==200?"OK":status==206?"Partial Content":status==400?"Bad Request":status==401?"Unauthorized":status==403?"Forbidden":status==404?"Not Found":status==416?"Range Not Satisfiable":"Internal Server Error";int z=snprintf(h,sizeof h,"HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n%s\r\n",status,reason,type,n,extra?extra:"");send_all(fd,h,(size_t)z);if(n)send_all(fd,body,n);}
static void json_response(int fd,int status,const char *json,const char *extra){response(fd,status,"application/json; charset=utf-8",json,strlen(json),extra);}
static void error_json(int fd,int status,const char *msg){char *e=json_escape(msg);char b[4096];snprintf(b,sizeof b,"{\"error\":%s}",e?e:"\"error\"");free(e);json_response(fd,status,b,NULL);}
static int json_has_key(const char *json,const char *key){char pat[128];snprintf(pat,sizeof pat,"\"%s\"",key);return strstr(json,pat)!=NULL;}
static int json_string_value(const char *json,const char *key,char *out,size_t cap){char pat[128];snprintf(pat,sizeof pat,"\"%s\"",key);const char*p=strstr(json,pat);if(!p)return -1;p=strchr(p,':');if(!p)return -1;p++;while(isspace((unsigned char)*p))p++;if(*p!='\"')return -1;p++;size_t n=0;while(*p&&*p!='\"'&&n+1<cap){if(*p=='\\'&&p[1]){p++;char c=*p++;if(c=='n')out[n++]='\n';else if(c=='r')out[n++]='\r';else if(c=='t')out[n++]='\t';else out[n++]=c;}else out[n++]=*p++;}out[n]=0;return *p=='\"'?0:-1;}
static int json_scalar_string(const char *json,const char *key,char *out,size_t cap,const char *def){char pat[128];snprintf(pat,sizeof pat,"\"%s\"",key);const char*p=strstr(json,pat);if(!p){snprintf(out,cap,"%s",def?def:"");return -1;}p=strchr(p,':');if(!p)return -1;p++;while(isspace((unsigned char)*p))p++;if(*p=='\"'){return json_string_value(json,key,out,cap);}size_t n=strcspn(p,",}\r\n \t");if(n>=cap)n=cap-1;memcpy(out,p,n);out[n]=0;return 0;}
static long json_long_value(const char *json,const char *key,long def){char pat[128];snprintf(pat,sizeof pat,"\"%s\"",key);const char*p=strstr(json,pat);if(!p)return def;p=strchr(p,':');if(!p)return LONG_MIN;p++;while(isspace((unsigned char)*p))p++;int quoted=*p=='\"';if(quoted){p++;char *e;long v=strtol(p,&e,10);if(e==p||*e!='\"')return LONG_MIN;return v;}char *e;double d=strtod(p,&e);if(e==p||!isfinite(d)||d>(double)LONG_MAX||d<(double)LONG_MIN)return LONG_MIN;if(*e&&*e!=','&&*e!='}'&&!isspace((unsigned char)*e))return LONG_MIN;return (long)d;}
static double json_double_value(const char *json,const char *key,double def){char pat[128];snprintf(pat,sizeof pat,"\"%s\"",key);const char*p=strstr(json,pat);if(!p)return def;p=strchr(p,':');if(!p)return def;p++;while(isspace((unsigned char)*p))p++;int quoted=*p=='\"';if(quoted)p++;char*e;double v=strtod(p,&e);if(e==p||!isfinite(v)||(quoted&&*e!='\"'))return def;if(!quoted&&*e&&*e!=','&&*e!='}'&&!isspace((unsigned char)*e))return def;return v;}
static void query_value(const char *query,const char *key,char *out,size_t cap,const char *def);
static void url_decode(char *s);
static long query_long_value(const char *query,const char *key,long def){char pat[128];snprintf(pat,sizeof pat,"%s=",key);const char*p=query;while(p&&*p){if(!strncmp(p,pat,strlen(pat))){p+=strlen(pat);size_t n=strcspn(p,"&");if(!n)return LONG_MIN;char b[64];if(n>=sizeof b)return LONG_MIN;memcpy(b,p,n);b[n]=0;url_decode(b);char*e;long v=strtol(b,&e,10);return e==b||*e?LONG_MIN:v;}p=strchr(p,'&');if(p)p++;}return def;}
static int json_bool_value(const char *json,const char *key){char pat[128];snprintf(pat,sizeof pat,"\"%s\"",key);const char*p=strstr(json,pat);if(!p)return 0;p=strchr(p,':');if(!p)return 0;p++;while(isspace((unsigned char)*p))p++;return !strncmp(p,"true",4)||!strncmp(p,"1",1);}
static void url_decode(char *s){char *r=s,*w=s;while(*r){if(*r=='%'&&isxdigit((unsigned char)r[1])&&isxdigit((unsigned char)r[2])){char h[3]={r[1],r[2],0};*w++=(char)strtol(h,NULL,16);r+=3;}else if(*r=='+'){*w++=' ';r++;}else *w++=*r++;}*w=0;}
static void query_value(const char *query,const char *key,char *out,size_t cap,const char *def){if(def)snprintf(out,cap,"%s",def);else out[0]=0;char pat[128];snprintf(pat,sizeof pat,"%s=",key);const char*p=query;while(p&&*p){if(!strncmp(p,pat,strlen(pat))){p+=strlen(pat);size_t n=strcspn(p,"&");if(n>=cap)n=cap-1;memcpy(out,p,n);out[n]=0;url_decode(out);return;}p=strchr(p,'&');if(p)p++;}}
static int lan_allowed(const char *ip){struct in_addr a;if(inet_pton(AF_INET,ip,&a)!=1)return !strcmp(ip,"::1");uint32_t x=ntohl(a.s_addr);return (x>>24)==127||(x>>24)==10||(x>>20)==0xac1||(x>>16)==0xc0a8;}
static void token_make(char out[65]){unsigned char b[32];int fd=open("/dev/urandom",O_RDONLY);size_t got=0;if(fd>=0){while(got<sizeof b){ssize_t n=read(fd,b+got,sizeof b-got);if(n<0){if(errno==EINTR)continue;break;}if(!n)break;got+=(size_t)n;}close(fd);}if(got<sizeof b){for(size_t i=got;i<sizeof b;i++)b[i]=(unsigned char)(rand()&255);}static const char h[]="0123456789abcdef";for(int i=0;i<32;i++){out[i*2]=h[b[i]>>4];out[i*2+1]=h[b[i]&15];}out[64]=0;}
static int session_user(const char *headers,char *user,size_t cap,char token[65]){const char*p=strcasestr(headers,"\nCookie:");if(!p)return 0;p=strchr(p,':')+1;while(*p==' ')p++;const char*e=strchr(p,'\n');size_t n=e?(size_t)(e-p):strlen(p);char c[2048];if(n>=sizeof c)n=sizeof c-1;memcpy(c,p,n);c[n]=0;char *v=NULL,*cur=c;while(*cur){while(*cur==' '||*cur=='\t'||*cur==';')cur++;if(!*cur)break;char *eq=strchr(cur,'=');if(!eq)break;char *end=strpbrk(eq+1,";\r\n");size_t kn=(size_t)(eq-cur);if(kn==12&&!strncmp(cur,"oc_commander",12)){v=eq+1;if(end)*end=0;break;}cur=end?end+1:eq+1;}if(!v||strlen(v)!=64)return 0;strcpy(token,v);time_t now=time(NULL);int ok=0;pthread_mutex_lock(&session_mutex);for(int i=0;i<MAX_SESSIONS;i++)if(!strcmp(sessions[i].token,token)){if(now-sessions[i].last<=1800){sessions[i].last=now;snprintf(user,cap,"%s",sessions[i].user);ok=1;}else memset(&sessions[i],0,sizeof sessions[i]);break;}pthread_mutex_unlock(&session_mutex);return ok;}
struct account_info {uid_t uid;gid_t gid;char home[PATH_MAX];char shell[PATH_MAX];char passwd_hash[512];};
static int account_lookup(const char *name,struct account_info *out){struct passwd pw,*result=NULL;char buf[16384];int rc=getpwnam_r(name,&pw,buf,sizeof buf,&result);if(rc||!result)return -1;memset(out,0,sizeof *out);out->uid=pw.pw_uid;out->gid=pw.pw_gid;snprintf(out->home,sizeof out->home,"%s",pw.pw_dir?pw.pw_dir:"/");snprintf(out->shell,sizeof out->shell,"%s",pw.pw_shell?pw.pw_shell:"/bin/sh");snprintf(out->passwd_hash,sizeof out->passwd_hash,"%s",pw.pw_passwd?pw.pw_passwd:"");return 0;}
static pthread_mutex_t auth_mutex=PTHREAD_MUTEX_INITIALIZER;
static int login_user(const char *name,const char *pass){pthread_mutex_lock(&auth_mutex);if(!*name||strlen(name)>64||!*pass||strlen(pass)>1024){pthread_mutex_unlock(&auth_mutex);return 0;}struct account_info acct;if(account_lookup(name,&acct)||!acct.shell[0]||!strcmp(acct.shell,"/sbin/nologin")||!strcmp(acct.shell,"/usr/sbin/nologin")||!strcmp(acct.shell,"/bin/false")){pthread_mutex_unlock(&auth_mutex);return 0;}struct spwd sp,*sp_result=NULL;char sbuf[16384];const char *hash=acct.passwd_hash;if(getspnam_r(name,&sp,sbuf,sizeof sbuf,&sp_result)==0&&sp_result)hash=sp.sp_pwdp;if(!hash||!*hash||hash[0]=='!'||hash[0]=='*'||hash[0]=='x'){pthread_mutex_unlock(&auth_mutex);return 0;}char *got=crypt(pass,hash);int ok=0;if(got&&strlen(got)==strlen(hash)){unsigned char diff=0;for(size_t i=0;i<strlen(hash);i++)diff|=(unsigned char)got[i]^(unsigned char)hash[i];ok=diff==0;}pthread_mutex_unlock(&auth_mutex);return ok;}
static void session_add(const char *user,char token[65]){token_make(token);pthread_mutex_lock(&session_mutex);int slot=0;time_t oldest=LONG_MAX;for(int i=0;i<MAX_SESSIONS;i++){if(!sessions[i].token[0]){slot=i;oldest=0;break;}if(sessions[i].last<oldest){oldest=sessions[i].last;slot=i;}}memcpy(sessions[slot].token,token,65);size_t un=strnlen(user,64);memcpy(sessions[slot].user,user,un);sessions[slot].user[un]=0;sessions[slot].last=time(NULL);pthread_mutex_unlock(&session_mutex);}
static void session_del(const char *token){pthread_mutex_lock(&session_mutex);for(int i=0;i<MAX_SESSIONS;i++)if(!strcmp(sessions[i].token,token))memset(&sessions[i],0,sizeof sessions[i]);pthread_mutex_unlock(&session_mutex);}
static void percent_decode(char *s){char*r=s,*w=s;while(*r){if(*r=='%'&&isxdigit((unsigned char)r[1])&&isxdigit((unsigned char)r[2])){char h[3]={r[1],r[2],0};*w++=(char)strtol(h,NULL,16);r+=3;}else *w++=*r++;}*w=0;}
static char *normalize_absolute(const char *p){if(!p||!*p)p="/";char input[PATH_MAX];size_t n=strlen(p);if(n>=sizeof input-2)return NULL;if(*p!='/'){input[0]='/';memcpy(input+1,p,n+1);}else memcpy(input,p,n+1);char out[PATH_MAX];size_t used=1;out[0]='/';out[1]=0;char *save=NULL;for(char *part=strtok_r(input,"/",&save);part;part=strtok_r(NULL,"/",&save)){if(!strcmp(part,".")||!*part)continue;if(!strcmp(part,"..")){if(used>1){used--;while(used>1&&out[used-1]!='/')used--;out[used]=0;}continue;}size_t z=strlen(part);if(used+z+1>=sizeof out)return NULL;if(used>1)out[used++]='/';memcpy(out+used,part,z);used+=z;out[used]=0;}return strdup(out);}
static char *path_safe(const char *p){if(!p||!*p)p="/";char tmp[PATH_MAX];size_t n=strlen(p);if(n>=sizeof tmp)return NULL;memcpy(tmp,p,n+1);percent_decode(tmp);return normalize_absolute(tmp);}
static int append_checked(char *out,size_t cap,size_t *used,const char *part){size_t n=strlen(part);if(n>=cap-*used)return -1;memcpy(out+*used,part,n);*used+=n;out[*used]=0;return 0;}
static void canonical_path(const char *p,char out[PATH_MAX]){
    char *v=path_safe(p);if(!v){out[0]=0;return;}
    for(int links=0;links<40;links++){
        if(realpath(v,out)){free(v);return;}
        char current[PATH_MAX],suffix[PATH_MAX]="";snprintf(current,sizeof current,"%s",v);int restart=0;
        for(int tries=0;tries<PATH_MAX/2;tries++){
            struct stat st;
            if(lstat(current,&st)==0&&S_ISLNK(st.st_mode)){
                char linkto[PATH_MAX];ssize_t n=readlink(current,linkto,sizeof linkto-1);if(n<0)break;linkto[n]=0;
                char combined[PATH_MAX]="";size_t used=0;
                if(linkto[0]!='/'){
                    char parent[PATH_MAX];snprintf(parent,sizeof parent,"%s",current);char *slash=strrchr(parent,'/');
                    if(slash==parent)parent[1]=0;else if(slash)*slash=0;if(!*parent)strcpy(parent,"/");
                    if(append_checked(combined,sizeof combined,&used,parent))break;
                    if(strcmp(parent,"/")&&append_checked(combined,sizeof combined,&used,"/"))break;
                }
                if(append_checked(combined,sizeof combined,&used,linkto))break;
                if(suffix[0]){if(used&&combined[used-1]!='/'&&append_checked(combined,sizeof combined,&used,"/"))break;if(append_checked(combined,sizeof combined,&used,suffix))break;}
                char *next=normalize_absolute(combined);if(!next)break;free(v);v=next;restart=1;break;
            }
            if(realpath(current,out)){
                if(suffix[0]){size_t used=strlen(out);if(used>1&&out[used-1]!='/')append_checked(out,PATH_MAX,&used,"/");append_checked(out,PATH_MAX,&used,suffix);}
                free(v);return;
            }
            if(!strcmp(current,"/"))break;
            char *slash=strrchr(current,'/');if(!slash)break;
            char nextsuffix[PATH_MAX]="";size_t used=0;
            if(append_checked(nextsuffix,sizeof nextsuffix,&used,slash+1))break;
            if(suffix[0]){if(append_checked(nextsuffix,sizeof nextsuffix,&used,"/"))break;if(append_checked(nextsuffix,sizeof nextsuffix,&used,suffix))break;}
            strcpy(suffix,nextsuffix);
            if(slash==current)current[1]=0;else *slash=0;
        }
        if(!restart)break;
    }
    snprintf(out,PATH_MAX,"%s",v);free(v);
}
static int normalize_into(char out[PATH_MAX],const char *p){char *v=path_safe(p);if(!v)return -1;snprintf(out,PATH_MAX,"%s",v);free(v);return 0;}
static gid_t saved_groups[256];static int saved_group_count;
static int fs_enter(const char *user,uid_t *olduid,gid_t *oldgid){struct account_info acct;if(account_lookup(user,&acct)){errno=ENOENT;return -1;}pthread_mutex_lock(&fs_mutex);*olduid=0;*oldgid=0;saved_group_count=getgroups(256,saved_groups);if(saved_group_count<0){pthread_mutex_unlock(&fs_mutex);return -1;}int ng=256;gid_t groups[256];if(getgrouplist(user,acct.gid,groups,&ng)<0||ng>256){pthread_mutex_unlock(&fs_mutex);return -1;}if(setgroups((size_t)ng,groups)){pthread_mutex_unlock(&fs_mutex);return -1;}(void)setfsgid(acct.gid);(void)setfsuid(acct.uid);return 0;}
static void fs_leave(uid_t u,gid_t g){(void)setfsuid(u);(void)setfsgid(g);if(saved_group_count>=0)(void)setgroups((size_t)saved_group_count,saved_groups);pthread_mutex_unlock(&fs_mutex);}
static int custom_match(const char *path,int ancestors,int exact);
static void static_file(int fd,const char *base,const char *name){char path[PATH_MAX];snprintf(path,sizeof path,"%s/www/%s",base,name);size_t n;char *b=read_file(path,&n);if(!b){error_json(fd,404,"Not found");return;}const char *type=strstr(name,".js")?"application/javascript; charset=utf-8":strstr(name,".css")?"text/css; charset=utf-8":"text/html; charset=utf-8";response(fd,200,type,b,n,"Cache-Control: no-cache\r\n");free(b);}

static int path_join(char *out,size_t cap,const char *a,const char *b){size_t x=strlen(a),y=strlen(b);if(x+y+2>cap)return -1;memcpy(out,a,x);if(x&&a[x-1]=='/')x--;out[x++]='/';memcpy(out+x,b,y+1);return 0;}
static int inside_path(const char *path,const char *root){size_t n=strlen(root);return !strncmp(path,root,n)&&(path[n]=='/'||path[n]==0||(!strcmp(root,"/")));}
static int custom_match(const char *path,int ancestors,int exact){uid_t old=setfsuid(0);FILE*f=fopen("/usr/data/opencreator/commander/protected.json","r");int result=0;if(f){char b[65536];size_t n=fread(b,1,sizeof b-1,f);fclose(f);b[n]=0;char*p=b;while((p=strchr(p,'\"'))){p++;char*e=strchr(p,'\"');if(!e)break;*e=0;if((inside_path(path,p)&&(!exact||!strcmp(path,p)))||(ancestors&&inside_path(p,path))){result=1;break;}p=e+1;}}setfsuid(old);return result;}
static void protection_json(const char *path,char *out,size_t cap){char real[PATH_MAX];canonical_path(path,real);int permanent=!strcmp(real,"/usr/prog/app_startup.sh"),custom=custom_match(real,0,0)>0,root=custom_match(real,0,1)>0;snprintf(out,cap,"\"protected\":%s,\"permanent\":%s,\"system\":%s,\"custom\":%s,\"custom_root\":%s",(permanent||custom)?"true":"false",permanent?"true":"false",permanent?"true":"false",custom?"true":"false",root?"true":"false");}
static int ensure_mutable(const char *path,int ancestors){char real[PATH_MAX];canonical_path(path,real);if(!strcmp(real,"/usr/prog/app_startup.sh")||(ancestors&&inside_path("/usr/prog/app_startup.sh",real))||custom_match(real,ancestors,0)>0){errno=EPERM;return -1;}return 0;}
static int remove_tree(const char *path){struct stat st;if(lstat(path,&st))return -1;if(!S_ISDIR(st.st_mode)||S_ISLNK(st.st_mode))return unlink(path);DIR*d=opendir(path);if(!d)return -1;struct dirent*e;int rc=0;while((e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;char p[PATH_MAX];if(snprintf(p,sizeof p,"%s/%s",path,e->d_name)>=(int)sizeof p){rc=-1;break;}if(remove_tree(p))rc=-1;}closedir(d);if(rmdir(path))rc=-1;return rc;}
static pthread_mutex_t protection_mutex=PTHREAD_MUTEX_INITIALIZER;
static int save_protection(const char *path,int enable){char target[PATH_MAX];canonical_path(path,target);if(!strcmp(target,"/"))return -2;if(!strcmp(target,"/usr/prog/app_startup.sh"))return -3;pthread_mutex_lock(&protection_mutex);char values[256][PATH_MAX];int count=0;FILE*f=fopen("/usr/data/opencreator/commander/protected.json","r");if(f){char b[65536];size_t n=fread(b,1,sizeof b-1,f);fclose(f);b[n]=0;char*p=b;while((p=strchr(p,'\"'))&&count<256){p++;char*e=strchr(p,'\"');if(!e)break;size_t z=(size_t)(e-p);if(z<PATH_MAX){memcpy(values[count],p,z);values[count][z]=0;if(strcmp(values[count],target))count++;}p=e+1;}}
    if(enable&&count<256)snprintf(values[count++],PATH_MAX,"%s",target);
    char out[256*PATH_MAX];size_t used=0;used+=(size_t)snprintf(out+used,sizeof(out)-used,"[\n");for(int i=0;i<count;i++){char*e=json_escape(values[i]);used+=(size_t)snprintf(out+used,sizeof(out)-used,"%s  %s",i?",\n":"",e);free(e);}used+=(size_t)snprintf(out+used,sizeof(out)-used,"\n]\n");mkdir_p("/usr/data/opencreator/commander",0755);int rc=write_atomic("/usr/data/opencreator/commander/protected.json",out,used,0600);pthread_mutex_unlock(&protection_mutex);return rc;
}
static int header_value(const char *headers,const char *name,char *out,size_t cap){char pat[128];snprintf(pat,sizeof pat,"\n%s:",name);const char*p=strcasestr(headers,pat);if(!p)return -1;p=strchr(p,':')+1;while(*p==' '||*p=='\t')p++;size_t n=strcspn(p,"\r\n");while(n&&isspace((unsigned char)p[n-1]))n--;if(n>=cap)n=cap-1;memcpy(out,p,n);out[n]=0;return 0;}
static int origin_ok(const char *headers){const char *o=strcasestr(headers,"\nOrigin:");if(!o)return 1;o=strchr(o,':')+1;while(*o==' ')o++;const char *e=strchr(o,'\r');if(!e)e=strchr(o,'\n');if(!e)return 0;char origin[512];size_t n=(size_t)(e-o);if(n>=sizeof origin)return 0;memcpy(origin,o,n);origin[n]=0;const char*h=strcasestr(headers,"\nHost:");if(!h)return 0;h=strchr(h,':')+1;while(*h==' ')h++;e=strchr(h,'\r');if(!e)e=strchr(h,'\n');if(!e)return 0;char host[512];n=(size_t)(e-h);if(n>=sizeof host)return 0;memcpy(host,h,n);host[n]=0;char *scheme=strstr(origin,"://");if(!scheme)return 0;return !strcasecmp(scheme+3,host);}

static uint32_t rol32(uint32_t x,unsigned n){return (x<<n)|(x>>(32-n));}
static void sha1_sum(const unsigned char *data,size_t len,unsigned char out[20]){uint32_t h0=0x67452301,h1=0xefcdab89,h2=0x98badcfe,h3=0x10325476,h4=0xc3d2e1f0;uint64_t bits=(uint64_t)len*8;size_t total=((len+9+63)/64)*64;unsigned char *m=calloc(total,1);memcpy(m,data,len);m[len]=0x80;for(int i=0;i<8;i++)m[total-1-i]=(unsigned char)(bits>>(8*i));for(size_t off=0;off<total;off+=64){uint32_t w[80];for(int i=0;i<16;i++)w[i]=((uint32_t)m[off+i*4]<<24)|((uint32_t)m[off+i*4+1]<<16)|((uint32_t)m[off+i*4+2]<<8)|m[off+i*4+3];for(int i=16;i<80;i++)w[i]=rol32(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);uint32_t a=h0,b=h1,c=h2,d=h3,e=h4;for(int i=0;i<80;i++){uint32_t f,k;if(i<20){f=(b&c)|((~b)&d);k=0x5a827999;}else if(i<40){f=b^c^d;k=0x6ed9eba1;}else if(i<60){f=(b&c)|(b&d)|(c&d);k=0x8f1bbcdc;}else{f=b^c^d;k=0xca62c1d6;}uint32_t t=rol32(a,5)+f+e+k+w[i];e=d;d=c;c=rol32(b,30);b=a;a=t;}h0+=a;h1+=b;h2+=c;h3+=d;h4+=e;}free(m);uint32_t h[]={h0,h1,h2,h3,h4};for(int i=0;i<5;i++){out[i*4]=(unsigned char)(h[i]>>24);out[i*4+1]=(unsigned char)(h[i]>>16);out[i*4+2]=(unsigned char)(h[i]>>8);out[i*4+3]=(unsigned char)h[i];}}
static void b64(const unsigned char *in,size_t n,char *out){static const char t[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";size_t i=0,o=0;while(i<n){uint32_t v=(uint32_t)in[i++]<<16;int rem=(int)(n-(i-1));if(rem>1)v|=(uint32_t)in[i++]<<8;if(rem>2)v|=in[i++];out[o++]=t[(v>>18)&63];out[o++]=t[(v>>12)&63];out[o++]=rem>1?t[(v>>6)&63]:'=';out[o++]=rem>2?t[v&63]:'=';}out[o]=0;}
static int ws_exact(int fd,void *buf,size_t n){char*p=buf;while(n){ssize_t k=recv(fd,p,n,0);if(k<0){if(errno==EINTR)continue;if(errno==EAGAIN||errno==EWOULDBLOCK)return -2;return -1;}if(!k)return -1;p+=k;n-=(size_t)k;}return 0;}
static int ws_send(int fd,const void *payload,size_t n,int opcode){unsigned char h[10];size_t z=0;h[z++]=(unsigned char)(0x80|(opcode&15));if(n<126)h[z++]=(unsigned char)n;else if(n<65536){h[z++]=126;h[z++]=(unsigned char)(n>>8);h[z++]=(unsigned char)n;}else{h[z++]=127;for(int i=7;i>=0;i--)h[z++]=(unsigned char)((uint64_t)n>>(i*8));}return send_all(fd,h,z)||send_all(fd,payload,n)?-1:0;}
static int ws_recv(int fd,unsigned char **data,size_t *len,int *opcode){unsigned char h[2];int rc=ws_exact(fd,h,2);if(rc)return rc;*opcode=h[0]&15;uint64_t n=h[1]&127;if(n==126){unsigned char b[2];rc=ws_exact(fd,b,2);if(rc)return rc;n=((uint64_t)b[0]<<8)|b[1];}else if(n==127){unsigned char b[8];rc=ws_exact(fd,b,8);if(rc)return rc;n=0;for(int i=0;i<8;i++)n=(n<<8)|b[i];}if(n>1024*1024)return -1;unsigned char mask[4]={0};int masked=h[1]&128;if(masked){rc=ws_exact(fd,mask,4);if(rc)return rc;}unsigned char*p=malloc((size_t)n+1);if(!p)return -1;if(n){rc=ws_exact(fd,p,(size_t)n);if(rc){free(p);return rc;}}if(masked)for(size_t i=0;i<n;i++)p[i]^=mask[i%4];p[n]=0;*data=p;*len=(size_t)n;return 0;}
static const char *tool_command(const char *tool){static const struct {const char*n,*c;} t[]={
{"htop","/opt/bin/htop"},{"mc","/opt/bin/mc"},{"dmesg","trap 'stop=1' INT; stop=; while [ -z \"$stop\" ]; do clear; echo 'Kernel log - Ctrl+C to stop'; dmesg | tail -n 40; sleep 2; done"},{"ports","/opt/bin/lsof -nP -iTCP -sTCP:LISTEN; /opt/bin/lsof -nP -iUDP"},{"disk","df -h"},{"ncdu","/opt/bin/ncdu -x /usr/data"},{"iftop","iftop"},{"iperf3","echo 'iperf3 server - on the PC run: iperf3 -c <printer IP>  (Ctrl+C to stop)'; iperf3 -s"},{"updates","/opt/bin/opkg update && { echo; echo '== Upgradable (nothing is installed) =='; /opt/bin/opkg list-upgradable; }"},{"tree","tree -L 2 /usr/data/opencreator"},{"cpudetails","echo '== CPU information =='; sed -n '1,18p' /proc/cpuinfo; echo; echo 'Logical processors:'; grep -c '^processor' /proc/cpuinfo"},{"modules","echo '== Loaded kernel modules =='; cat /proc/modules"},{"interrupts","echo '== System interrupts =='; cat /proc/interrupts"},{"sysinfo","echo '== System =='; uname -a; echo; echo '== Uptime =='; uptime; echo; echo '== CPU =='; grep -m 1 -E 'model name|system type|cpu model' /proc/cpuinfo; echo; echo '== Memory =='; grep -E '^(MemTotal|MemFree|MemAvailable|SwapTotal|SwapFree):' /proc/meminfo"},{"processes","ps w"},{"mounts","echo '== Mounted filesystems =='; mount; echo; echo '== Disk usage =='; df -h"},{"connections","netstat -an"},{"ping","printf 'Enter hostname or IP address: '; read -r HOST; if [ -n \"$HOST\" ]; then ping -c 4 \"$HOST\"; else echo 'No host entered.'; fi"},{"plugins","/usr/data/opencreator/plugins/opencreator-commander/bin/commander plugins-report"},{"bigfiles","echo 'Scanning /usr/data (size in KB)...'; find /usr/data -xdev -type f -exec du -k {} + 2>/dev/null | sort -rn | head -n 20"},{"pluginlogs","find /usr/data/logs /usr/data/opencreator -type f -name '*.log' 2>/dev/null | while read -r f; do out=$(tail -n 300 \"$f\" | grep -iE 'error|exception|traceback|fail' | tail -n 5); [ -n \"$out\" ] && printf '\\n== %s ==\\n%s\\n' \"$f\" \"$out\"; done; echo; echo 'Done.'"},{"netinfo","echo '== Addresses =='; ip addr show; echo; echo '== Routes =='; ip route show; echo; echo '== Wi-Fi signal (/proc/net/wireless) =='; if [ \"$(wc -l < /proc/net/wireless 2>/dev/null || echo 0)\" -gt 2 ]; then cat /proc/net/wireless; else echo 'Not available'; fi"},{"sensors","trap 'stop=1' INT; stop=; while [ -z \"$stop\" ]; do clear; echo 'Temperature and load - Ctrl+C to stop'; echo; uptime; echo; grep -E '^(MemTotal|MemFree|MemAvailable|SwapTotal|SwapFree):' /proc/meminfo; echo; found=; for f in /sys/class/thermal/thermal_zone*/temp /sys/class/hwmon/hwmon*/temp*_input; do v=$(cat \"$f\" 2>/dev/null) || continue; found=1; echo \"$f: $v (raw, usually millidegrees C)\"; done; [ -n \"$found\" ] || echo 'No temperature sensors exposed'; sleep 2; done"},{"ifstats","echo '== Network interface statistics =='; for d in /sys/class/net/*; do [ -d \"$d\" ] || continue; name=${d##*/}; rx=$(cat \"$d/statistics/rx_bytes\" 2>/dev/null); tx=$(cat \"$d/statistics/tx_bytes\" 2>/dev/null); echo \"$name: RX ${rx:-N/A} bytes | TX ${tx:-N/A} bytes\"; done"},{"dirusage","echo '== Largest entries in /usr/data (top level) =='; du -sk /usr/data/* 2>/dev/null | sort -n | tail -n 15"},{"kerrors","out=$(dmesg | grep -iE 'error|fail|warn|oops|panic|version magic' | tail -n 60); echo \"${out:-No matching messages}\""},{"topram","echo '== Top 15 by RAM =='; for f in /proc/[0-9]*/status; do awk '/^Name:/{n=$2} /^Pid:/{p=$2} /^VmRSS:/{r=$2} END{if(r) print r,p,n}' \"$f\" 2>/dev/null; done | sort -rn | head -n 15 | awk '{printf \"%8d KB  PID %-6s %s\\n\",$1,$2,$3}'"},{"usb","for d in /sys/bus/usb/devices/*; do [ -f \"$d/idVendor\" ] || continue; echo \"${d##*/} $(cat \"$d/idVendor\"):$(cat \"$d/idProduct\") $(cat \"$d/manufacturer\" 2>/dev/null) $(cat \"$d/product\" 2>/dev/null)\"; done"},{"nettest","GW=$(ip route show default | awk '{print $3; exit}'); [ -n \"$GW\" ] || echo 'FAIL  no default gateway'; for h in $GW 1.1.1.1 github.com; do if ping -c 2 -W 3 \"$h\" >/dev/null 2>&1; then echo \"OK    $h\"; else echo \"FAIL  $h\"; fi; done"},{NULL,NULL}};for(int i=0;t[i].n;i++)if(!strcmp(tool,t[i].n))return t[i].c;return NULL;}
static void terminal_ws(int fd,const char *headers,const char *query,const char *user,const char *base){const char *k=strcasestr(headers,"\nSec-WebSocket-Key:");if(!k){error_json(fd,400,"Missing WebSocket key");return;}k=strchr(k,':')+1;while(*k==' ')k++;char key[256];size_t kn=strcspn(k,"\r\n");if(kn>=sizeof key)return;memcpy(key,k,kn);key[kn]=0;char src[512];snprintf(src,sizeof src,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key);unsigned char digest[20];sha1_sum((unsigned char*)src,strlen(src),digest);char accept[64];b64(digest,20,accept);char responseh[512];int hn=snprintf(responseh,sizeof responseh,"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",accept);send_all(fd,responseh,(size_t)hn);
    struct account_info acct;if(account_lookup(user,&acct))return;char querybuf[8192];snprintf(querybuf,sizeof querybuf,"%s",query?query:"");char cwd[PATH_MAX],mode[32],tool[64];query_value(querybuf,"cwd",cwd,sizeof cwd,acct.home[0]?acct.home:"/");query_value(querybuf,"mode",mode,sizeof mode,"ssh");query_value(querybuf,"tool",tool,sizeof tool,"");if(cwd[0]!='/'){size_t cz=strlen(cwd);if(cz>=sizeof cwd-1)cwd[sizeof cwd-2]=0;memmove(cwd+1,cwd,strlen(cwd)+1);cwd[0]='/';}int master=-1;pid_t pid=forkpty(&master,NULL,NULL,NULL);if(pid<0)return;if(pid>0)log_message("terminal session started user=%s pid=%ld",user,(long)pid);if(pid==0){close_inherited();initgroups(user,acct.gid);setgid(acct.gid);setuid(acct.uid);if(chdir(cwd))chdir(acct.home[0]?acct.home:"/");setenv("TERM","xterm-256color",1);setenv("COLORTERM","truecolor",1);setenv("HOME",acct.home[0]?acct.home:"/",1);setenv("USER",user,1);setenv("LOGNAME",user,1);setenv("PS1","\\u@\\h:\\w\\$ ",1);unsetenv("OC_BANNER_SHOWN");char shell[PATH_MAX];snprintf(shell,sizeof shell,"%s",acct.shell[0]&&access(acct.shell,X_OK)==0?acct.shell:"/bin/sh");if(!strcmp(mode,"tmux")){char tmux[PATH_MAX];snprintf(tmux,sizeof tmux,"%s/bin/tmux.conf",base);execl("/opt/bin/tmux","tmux","-f",tmux,"new-session","-A","-s","commander",(char*)NULL);_exit(127);}if((!strcmp(shell,"/bin/sh")||!strcmp(shell,"/bin/ash"))&&access("/opt/bin/bash",X_OK)==0){strcpy(shell,"/opt/bin/bash");setenv("SHELL",shell,1);}if(!strcmp(strrchr(shell,'/')?strrchr(shell,'/')+1:shell,"bash")){char rc[PATH_MAX];snprintf(rc,sizeof rc,"%s/bin/shell.bashrc",base);char reportcmd[PATH_MAX+64];const char *cmd=tool_command(tool);if(!strcmp(tool,"plugins")){snprintf(reportcmd,sizeof reportcmd,"%s/bin/commander plugins-report",base);cmd=reportcmd;}if(cmd){setenv("OC_BANNER_SHOWN","1",1);setenv("PATH","/opt/bin:/opt/sbin:/usr/bin:/bin:/usr/sbin:/sbin",1);char script[16384];snprintf(script,sizeof script,"trap : INT\n%s\ntrap - INT\nexec \"$0\" --rcfile \"%s\" -i",cmd,rc);execl("/bin/sh","sh","-c",script,shell,(char*)NULL);}execl(shell,shell,"--rcfile",rc,"-i",(char*)NULL);}else{char reportcmd[PATH_MAX+64];const char *cmd=tool_command(tool);if(!strcmp(tool,"plugins")){snprintf(reportcmd,sizeof reportcmd,"%s/bin/commander plugins-report",base);cmd=reportcmd;}if(cmd){char script[16384];snprintf(script,sizeof script,"trap : INT\n%s\ntrap - INT\nexec \"$0\" -i",cmd);execl("/bin/sh","sh","-c",script,shell,(char*)NULL);}execl(shell,shell,"-i",(char*)NULL);}_exit(127);}
    fcntl(master,F_SETFL,fcntl(master,F_GETFL)|O_NONBLOCK);struct timeval wstv={0,150000};setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&wstv,sizeof wstv);setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&wstv,sizeof wstv);for(;;){fd_set r;FD_ZERO(&r);FD_SET(fd,&r);FD_SET(master,&r);int mx=fd>master?fd:master;struct timeval tv={0,150000};int z=select(mx+1,&r,NULL,NULL,&tv);if(z<0&&errno==EINTR)continue;if(z<0)break;if(FD_ISSET(master,&r)){unsigned char b[65536];ssize_t n=read(master,b,sizeof b);if(n<=0)break;if(ws_send(fd,b,(size_t)n,2))break;}if(FD_ISSET(fd,&r)){unsigned char *b=NULL;size_t n=0;int op;int wr=ws_recv(fd,&b,&n,&op);if(wr==-2)continue;if(wr)break;if(op==8){free(b);break;}if(op==1||op==2){if(n>0&&strstr((char*)b,"\"type\":\"resize\"")){int rows=24,cols=80;char *p=strstr((char*)b,"\"rows\"");if(p)rows=atoi(strchr(p,':')+1);p=strstr((char*)b,"\"cols\"");if(p)cols=atoi(strchr(p,':')+1);if(rows<5)rows=5;if(rows>200)rows=200;if(cols<20)cols=20;if(cols>400)cols=400;struct winsize ws={(unsigned short)rows,(unsigned short)cols,0,0};ioctl(master,TIOCSWINSZ,&ws);}else if(n&&write(master,b,n)<0){}}free(b);}int st;pid_t rpid=waitpid(pid,&st,WNOHANG);if(rpid==pid)break;}
    close(master);kill(-pid,SIGHUP);waitpid(pid,NULL,WNOHANG);log_message("terminal session closed user=%s",user);
}

static long python_round(double x){double lo=floor(x),frac=x-lo;if(frac<0.5)return (long)lo;if(frac>0.5)return (long)(lo+1);long base=(long)lo;return (base%2==0)?base:base+1;}
struct fs_entry {char name[NAME_MAX+1];int directory;};
static int fs_entry_cmp(const void *aa,const void *bb){const struct fs_entry*a=aa,*b=bb;if(a->directory!=b->directory)return b->directory-a->directory;return strcasecmp(a->name,b->name);}
static const char *mime_type(const char *path){const char *ext=strrchr(path,'.');if(!ext)return "application/octet-stream";if(!strcasecmp(ext,".jpg")||!strcasecmp(ext,".jpeg"))return "image/jpeg";if(!strcasecmp(ext,".png"))return "image/png";if(!strcasecmp(ext,".gif"))return "image/gif";if(!strcasecmp(ext,".webp"))return "image/webp";if(!strcasecmp(ext,".svg"))return "image/svg+xml";if(!strcasecmp(ext,".bmp"))return "image/bmp";if(!strcasecmp(ext,".ico"))return "image/x-icon";if(!strcasecmp(ext,".tif")||!strcasecmp(ext,".tiff"))return "image/tiff";if(!strcasecmp(ext,".mp4"))return "video/mp4";if(!strcasecmp(ext,".webm"))return "video/webm";if(!strcasecmp(ext,".mkv"))return "video/matroska";if(!strcasecmp(ext,".mov"))return "video/quicktime";if(!strcasecmp(ext,".avi"))return "video/x-msvideo";if(!strcasecmp(ext,".mp3"))return "audio/mpeg";if(!strcasecmp(ext,".wav"))return "audio/wav";if(!strcasecmp(ext,".ogg"))return "audio/ogg";if(!strcasecmp(ext,".m4a"))return "audio/mp4";if(!strcasecmp(ext,".pdf"))return "application/pdf";if(!strcasecmp(ext,".json"))return "application/json";if(!strcasecmp(ext,".txt"))return "text/plain";if(!strcasecmp(ext,".html"))return "text/html";if(!strcasecmp(ext,".css"))return "text/css";if(!strcasecmp(ext,".js"))return "text/javascript";return "application/octet-stream";}
/* ---- Languages: www/languages/<code>.json in the plugin, and the uploaded ones in the data folder, that come first:
 * outside the git folder, so an update of the plugin never meets them. Always UTF-8. */
#define DATA_DIR BASE "/commander"
#define LANGUAGE_MAX (256*1024)
#define MAX_LANGUAGES 64
static const char *data_dir(void){const char *d=getenv("COMMANDER_DATA");return d&&*d?d:DATA_DIR;}
static int valid_language(const char *s){
    size_t n=0,m=0;
    while(s[n]>='a'&&s[n]<='z')n++;
    if(n<2||n>3)return 0;
    if(!s[n])return 1;
    if(s[n++]!='-')return 0;
    while(isalnum((unsigned char)s[n+m]))m++;
    return m>=2&&m<=8&&!s[n+m];
}
static int language_file(const char *base,const char *code,char *out,size_t cap){
    snprintf(out,cap,"%s/languages/%s.json",data_dir(),code);
    if(!access(out,R_OK))return 1;
    snprintf(out,cap,"%s/www/languages/%s.json",base,code);
    return 0;
}
/* the value of a key of the object itself, not of one inside it: where it starts, or NULL */
static const char *top_value(const char *s,const char *key){
    size_t i=0,n=strlen(key);ws(s,&i);
    if(s[i++]!='{')return NULL;
    for(;;){
        ws(s,&i);size_t k=i;
        if(string_end(s,&i))return NULL;
        int same=i-k==n+2&&!memcmp(s+k+1,key,n);
        ws(s,&i);if(s[i++]!=':')return NULL;
        ws(s,&i);if(same)return s+i;
        if(value_end(s,&i))return NULL;
        ws(s,&i);if(s[i++]!=',')return NULL;
    }
}
static int top_string(const char *s,const char *key,char *out,size_t cap){
    const char *p=top_value(s,key);char tmp[1100];size_t i=0;
    if(!p||*p!='"'||string_end(p,&i)||i>=sizeof tmp-8)return -1;
    snprintf(tmp,sizeof tmp,"{\"v\":%.*s}",(int)i,p);
    return field_string(tmp,"v",out,cap);
}
/* value_end() calls itself for each level: never on something that is nested without end */
static int shallow(const char *s){
    int depth=0,in=0;
    for(;*s;s++){
        if(in){if(*s=='\\'&&s[1])s++;else if(*s=='"')in=0;}
        else if(*s=='"')in=1;
        else if((*s=='{'||*s=='[')&&++depth>8)return 0;
        else if(*s=='}'||*s==']')depth--;
    }
    return 1;
}
static int language_ok(const char *text,size_t n,char *code,size_t cap){
    char name[256];const char *p;
    if(n>LANGUAGE_MAX||strlen(text)!=n||!valid_utf8((const unsigned char*)text,n)||!shallow(text)||!json_is_object(text))return 0;
    if(top_string(text,"code",code,cap)||!valid_language(code)||top_string(text,"name",name,sizeof name)||!*name)return 0;
    return (p=top_value(text,"interface"))&&*p=='{';
}
static void current_language(char *out,size_t cap){
    char path[PATH_MAX];snprintf(path,sizeof path,"%s/language",data_dir());
    char *v=read_file(path,NULL);out[0]=0;
    if(v){v[strcspn(v,"\r\n")]=0;if(valid_language(v))snprintf(out,cap,"%s",v);free(v);}
}
static int code_cmp(const void *a,const void *b){return strcmp(a,b);}
static void languages_get(int fd,const char *base){
    char codes[MAX_LANGUAGES][16],path[PATH_MAX],current[16];int n=0;
    for(int from=0;from<2;from++){
        if(from)snprintf(path,sizeof path,"%s/languages",data_dir());else snprintf(path,sizeof path,"%s/www/languages",base);
        DIR *d=opendir(path);struct dirent *e;
        while(d&&n<MAX_LANGUAGES&&(e=readdir(d))){
            char code[16];size_t l=strlen(e->d_name);int k;
            if(l<7||l-5>=sizeof code||strcmp(e->d_name+l-5,".json"))continue;
            memcpy(code,e->d_name,l-5);code[l-5]=0;
            if(!valid_language(code))continue;
            for(k=0;k<n&&strcmp(codes[k],code);k++);
            if(k==n)snprintf(codes[n++],sizeof codes[0],"%s",code);
        }
        if(d)closedir(d);
    }
    qsort(codes,(size_t)n,sizeof codes[0],code_cmp);
    size_t cap=256+(size_t)n*4096,used=0;char *out=malloc(cap);
    if(!out){error_json(fd,500,"Out of memory");return;}
    current_language(current,sizeof current);
    used+=(size_t)snprintf(out,cap,"{\"current\":\"%s\",\"languages\":[",current);
    for(int k=0,first=1;k<n;k++){
        char name[256],native[256],code[16];size_t len;int uploaded=language_file(base,codes[k],path,sizeof path);
        char *text=read_file(path,&len);
        if(text&&language_ok(text,len,code,sizeof code)&&!strcmp(code,codes[k])&&!top_string(text,"name",name,sizeof name)){
            if(top_string(text,"native_name",native,sizeof native)||!*native)snprintf(native,sizeof native,"%s",name);
            char *a=json_escape(name),*b=json_escape(native);
            if(a&&b){used+=(size_t)snprintf(out+used,cap-used,"%s{\"code\":\"%s\",\"name\":%s,\"native_name\":%s,\"uploaded\":%s}",first?"":",",code,a,b,uploaded?"true":"false");first=0;}
            free(a);free(b);
        }
        free(text);
    }
    snprintf(out+used,cap-used,"]}");
    json_response(fd,200,out,NULL);free(out);
}
static void language_get(int fd,const char *base,const char *name){
    char code[16],path[PATH_MAX];size_t l=strlen(name),n;
    if(l<7||l-5>=sizeof code||strcmp(name+l-5,".json")){error_json(fd,404,"Not found");return;}
    memcpy(code,name,l-5);code[l-5]=0;
    if(!valid_language(code)){error_json(fd,404,"Not found");return;}
    language_file(base,code,path,sizeof path);
    char *text=read_file(path,&n);
    if(!text){error_json(fd,404,"Not found");return;}
    response(fd,200,"application/json; charset=utf-8",text,n,NULL);free(text);
}
static void language_upload(int fd,const char *text,size_t n){
    char code[16],path[PATH_MAX];
    if(n>LANGUAGE_MAX){error_json(fd,400,"Request body too large");return;}
    if(!language_ok(text,n,code,sizeof code)){error_json(fd,400,"Invalid language");return;}
    snprintf(path,sizeof path,"%s/languages",data_dir());mkdir_p(path,0755);
    snprintf(path,sizeof path,"%s/languages/%s.json",data_dir(),code);
    if(write_atomic(path,text,n,0644)){error_json(fd,400,"Cannot save the language");return;}
    log_message("language uploaded: %s",code);json_response(fd,200,"{\"ok\":true}",NULL);
}
/* "" = the one of the browser */
static void language_set(int fd,const char *base,const char *body){
    char code[16],path[PATH_MAX];
    if(!shallow(body)||!json_is_object(body)||top_string(body,"language",code,sizeof code)){error_json(fd,400,"Invalid language");return;}
    if(*code){
        if(!valid_language(code)){error_json(fd,400,"Invalid language");return;}
        language_file(base,code,path,sizeof path);
        if(access(path,R_OK)){error_json(fd,400,"Invalid language");return;}
    }
    mkdir_p(data_dir(),0755);snprintf(path,sizeof path,"%s/language",data_dir());
    if(write_atomic(path,code,strlen(code),0644)){error_json(fd,400,"Cannot save the language");return;}
    json_response(fd,200,"{\"ok\":true}",NULL);
}
static void handle_client(int fd,const char *peer,const char *base){
    char head[32768];size_t hn=0;char *sep=NULL;while(hn<sizeof head-1){ssize_t n=recv(fd,head+hn,sizeof head-1-hn,0);if(n<=0)return;hn+=(size_t)n;head[hn]=0;sep=strstr(head,"\r\n\r\n");if(sep)break;}if(!sep){error_json(fd,400,"Bad request");return;}size_t hlen=(size_t)(sep+4-head);char method[16],target[8192],version[16];if(sscanf(head,"%15s %8191s %15s",method,target,version)!=3){error_json(fd,400,"Bad request");return;}if(!lan_allowed(peer)){log_message("blocked non-LAN client %s",peer);error_json(fd,403,"LAN access only");return;}
    long clen=0;char *cl=strcasestr(head,"\nContent-Length:");if(cl)clen=strtol(strchr(cl,':')+1,NULL,10);long body_limit=0;if(!strcmp(method,"POST")){body_limit=!strcmp(target,"/api/login")?8192:!strcmp(target,"/api/plugins/action")?4096:1024*1024;}else if(!strcmp(method,"PUT")){body_limit=!strncmp(target,"/api/fs/upload",14)?(long)MAX_REQUEST:2*1024*1024;}if(clen<0||clen>body_limit){error_json(fd,400,"Request body too large");return;}char *body=calloc((size_t)clen+1,1);if(!body)return;size_t have=hn-hlen;if(have>(size_t)clen)have=(size_t)clen;if(have)memcpy(body,head+hlen,have);while(have<(size_t)clen){ssize_t n=recv(fd,body+have,(size_t)clen-have,0);if(n<=0){free(body);error_json(fd,400,"Incomplete request");return;}have+=(size_t)n;}
    char *q=strchr(target,'?');if(q)*q++=0;else q="";if((!strcmp(method,"POST")||!strcmp(method,"PUT"))&&!origin_ok(head)){free(body);error_json(fd,403,"Invalid request origin");return;}char user[65]={0},token[65]={0};int auth=session_user(head,user,sizeof user,token);
    if(!strcmp(method,"GET")&&(!strcmp(target,"/")||!strcmp(target,"/index.html"))){static_file(fd,base,"index.html");goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/app.js")){static_file(fd,base,"app.js");goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/style.css")){static_file(fd,base,"style.css");goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/api/health")){json_response(fd,200,"{\"name\":\"OpenCreator Commander\",\"version\":\"0.2.0\"}",NULL);goto done;}
    if(!strcmp(method,"POST")&&!strcmp(target,"/api/login")){if(!json_is_object(body)){error_json(fd,400,"Invalid request");goto done;}char u[128],p[2048];if(json_string_value(body,"username",u,sizeof u)||json_string_value(body,"password",p,sizeof p)){error_json(fd,400,"Invalid request");goto done;}if(!login_user(u,p)){log_message("failed login from %s for user %.64s",peer,u);usleep(500000);error_json(fd,401,"Invalid SSH username or password");goto done;}session_add(u,token);log_message("login accepted from %s as %s",peer,u);char *e=json_escape(u);char out[512],extra[256];snprintf(out,sizeof out,"{\"ok\":true,\"username\":%s}",e);snprintf(extra,sizeof extra,"Set-Cookie: oc_commander=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=1800\r\n",token);json_response(fd,200,out,extra);free(e);goto done;}
    if(!strcmp(method,"POST")&&!strcmp(target,"/api/logout")){session_del(token);json_response(fd,200,"{\"ok\":true}","Set-Cookie: oc_commander=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0\r\n");goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/api/session")){if(auth){char *e=json_escape(user);char out[256];snprintf(out,sizeof out,"{\"ok\":true,\"username\":%s}",e);json_response(fd,200,out,NULL);free(e);}else error_json(fd,401,"SSH login required");goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/ws/terminal")){if(!auth){error_json(fd,401,"SSH login required");goto done;}if(!origin_ok(head)){error_json(fd,403,"Invalid WebSocket origin");goto done;}char upgrade[64];if(header_value(head,"Upgrade",upgrade,sizeof upgrade)||strcasecmp(upgrade,"websocket")){error_json(fd,400,"WebSocket upgrade required");goto done;}terminal_ws(fd,head,q,user,base);goto done;}
    /* before the login: its page is translated too */
    if(!strcmp(method,"GET")&&!strcmp(target,"/api/languages")){languages_get(fd,base);goto done;}
    if(!strcmp(method,"GET")&&!strncmp(target,"/api/languages/",15)){language_get(fd,base,target+15);goto done;}
    if(!auth){error_json(fd,401,"SSH login required");goto done;}
    if(!strcmp(method,"POST")&&!strcmp(target,"/api/languages")){language_upload(fd,body,(size_t)clen);goto done;}
    if(!strcmp(method,"POST")&&!strcmp(target,"/api/language")){language_set(fd,base,body);goto done;}
    if(!strcmp(method,"POST")&&!strcmp(target,"/api/plugins/action")){if(!auth){error_json(fd,401,"SSH login required");goto done;}struct account_info acct;if(account_lookup(user,&acct)||acct.uid!=0){error_json(fd,403,"Root privileges required");goto done;}if(clen>4096||!json_is_object(body)){error_json(fd,400,clen>4096?"Request body too large":"Invalid request");goto done;}char id[256],act[64];if(json_string_value(body,"id",id,sizeof id)||json_string_value(body,"action",act,sizeof act)){error_json(fd,400,"Invalid request");goto done;}char force[2]={(char)(json_bool_value(body,"force")?'1':'0'),0};char cmd[PATH_MAX];snprintf(cmd,sizeof cmd,"%s/bin/commander",base);char *av[]={cmd,"plugins-action",id,act,force,NULL};char out[40000];int rc=run_capture(av,1000,out,sizeof out);if(rc<0)json_response(fd,500,"{\"error\":\"Plugin action timed out\"}",NULL);else json_response(fd,200,*out?out:"{\"ok\":false,\"output\":\"No output\"}",NULL);goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/api/plugins")){char cmd[PATH_MAX],out[1024*1024];snprintf(cmd,sizeof cmd,"%s/bin/commander",base);char checkv[16];query_value(q,"check",checkv,sizeof checkv,"0");char *av[]={cmd,"plugins-api",!strcmp(checkv,"1")?"--check":NULL,NULL};int rc=run_capture(av,120,out,sizeof out);if(rc)error_json(fd,500,"Cannot read plugin inventory");else json_response(fd,200,*out?out:"{\"checked\":false,\"catalogOk\":false,\"plugins\":[]}",NULL);goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/api/settings")){char colors[3][64]={{"#91a0b2"},{"#ffb15c"},{"#ff9f43"}};long fonts[3]={16,14,16};size_t sn;char *sv=read_file("/usr/data/opencreator/commander/settings.json",&sn);if(sv&&json_is_object(sv)){const char *ck[]={"color_rw","color_ro","color_system"};const char *fk[]={"font_base","font_labels","font_buttons"};for(int i=0;i<3;i++){char v[64];if(!json_string_value(sv,ck[i],v,sizeof v))snprintf(colors[i],sizeof colors[i],"%s",v);long fv=json_long_value(sv,fk[i],fonts[i]);if(fv!=LONG_MIN)fonts[i]=fv;}}free(sv);char out[512];snprintf(out,sizeof out,"{\"settings\":{\"color_rw\":\"%s\",\"color_ro\":\"%s\",\"color_system\":\"%s\",\"font_base\":%ld,\"font_labels\":%ld,\"font_buttons\":%ld}}",colors[0],colors[1],colors[2],fonts[0],fonts[1],fonts[2]);json_response(fd,200,out,NULL);goto done;}
    if(!strcmp(method,"GET")&&!strcmp(target,"/api/editor-window")){size_t n;char *v=read_file("/usr/data/opencreator/commander/editor-window.json",&n);if(v&&json_is_object(v)){char out[PATH_MAX+64];snprintf(out,sizeof out,"{\"geometry\":%s}",v);json_response(fd,200,out,NULL);free(v);}else{free(v);json_response(fd,200,"{\"geometry\":null}",NULL);}goto done;}
    if(!strcmp(method,"GET")&&(!strcmp(target,"/api/fs/list")||!strcmp(target,"/api/fs/read")||!strcmp(target,"/api/fs/hex"))){char raw[PATH_MAX],path[PATH_MAX];query_value(q,"path",raw,sizeof raw,"/");snprintf(path,sizeof path,"%s",raw);uid_t ou;gid_t og;if(fs_enter(user,&ou,&og)){error_json(fd,403,"Unable to apply account permissions");goto done;}char *real=path_safe(path);if(!real){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}
      if(!strcmp(target,"/api/fs/list")){
        DIR*d=opendir(real);if(!d){fs_leave(ou,og);free(real);error_json(fd,403,strerror(errno));goto done;}
        struct fs_entry *entries=NULL;size_t ec=0,cap=0;struct dirent*de;
        while((de=readdir(d))){if(!strcmp(de->d_name,".")||!strcmp(de->d_name,".."))continue;char full[PATH_MAX];if(path_join(full,sizeof full,real,de->d_name))continue;struct stat st;if(lstat(full,&st))continue;if(ec==cap){size_t nc=cap?cap*2:64;struct fs_entry *v=realloc(entries,nc*sizeof *v);if(!v)break;entries=v;cap=nc;}snprintf(entries[ec].name,sizeof entries[ec].name,"%s",de->d_name);entries[ec].directory=!S_ISLNK(st.st_mode)&&S_ISDIR(st.st_mode);ec++;}
        closedir(d);qsort(entries,ec,sizeof *entries,fs_entry_cmp);char *out=calloc(1,4*1024*1024);if(!out){free(entries);fs_leave(ou,og);free(real);error_json(fd,500,"Out of memory");goto done;}
        char parent[PATH_MAX];snprintf(parent,sizeof parent,"%s",real);if(strcmp(parent,"/")){char *ps=strrchr(parent,'/');if(ps==parent)parent[1]=0;else if(ps)*ps=0;}char *pr=json_escape(real),*pp=json_escape(parent);size_t used=(size_t)snprintf(out,4*1024*1024,"{\"path\":%s,\"parent\":%s,\"items\":[",pr,pp);free(pr);free(pp);
        int first_item=1;for(size_t k=0;k<ec&&used<4*1024*1024-2048;k++){char full[PATH_MAX];if(path_join(full,sizeof full,real,entries[k].name))continue;struct stat lst,st;if(lstat(full,&lst))continue;if(stat(full,&st))st=lst;const char *type=S_ISLNK(lst.st_mode)?"symlink":S_ISDIR(lst.st_mode)?"directory":"file";char *en=json_escape(entries[k].name),*ep=json_escape(full);char pf[256];protection_json(full,pf,sizeof pf);used+=(size_t)snprintf(out+used,4*1024*1024-used,"%s{\"name\":%s,\"path\":%s,\"type\":\"%s\",\"size\":%lld,\"mtime\":%lld,\"mode\":\"%04o\",%s}",first_item?"":",",en,ep,type,(long long)st.st_size,(long long)st.st_mtime,(unsigned)(st.st_mode&0777),pf);first_item=0;free(en);free(ep);}
        char rootpf[256];protection_json(real,rootpf,sizeof rootpf);used+=(size_t)snprintf(out+used,4*1024*1024-used,"],\"protection\":{%s}}",rootpf);free(entries);fs_leave(ou,og);json_response(fd,200,out,NULL);free(out);free(real);goto done;
      }
      if(!strcmp(target,"/api/fs/read")){struct stat st;if(stat(real,&st)||!S_ISREG(st.st_mode)){fs_leave(ou,og);free(real);error_json(fd,400,"Not a regular file");goto done;}if(st.st_size>2*1024*1024){fs_leave(ou,og);free(real);error_json(fd,400,"File is larger than the 2 MB editor limit");goto done;}size_t n;char *v=read_file(real,&n);int readerr=errno;fs_leave(ou,og);if(!v){free(real);error_json(fd,403,strerror(readerr));goto done;}if(!valid_utf8((unsigned char*)v,n)){free(v);free(real);error_json(fd,400,"File is not valid UTF-8");goto done;}char *ep=json_escape(real),*ev=json_escape_n(v,n);char pf[256];protection_json(real,pf,sizeof pf);if(!ep||!ev){free(ep);free(ev);free(v);free(real);error_json(fd,500,"Out of memory");goto done;}size_t ocap=strlen(ep)+strlen(ev)+strlen(pf)+64;char *out=malloc(ocap);if(!out){free(ep);free(ev);free(v);free(real);error_json(fd,500,"Out of memory");goto done;}snprintf(out,ocap,"{\"path\":%s,\"content\":%s,\"protection\":{%s}}",ep,ev,pf);json_response(fd,200,out,NULL);free(out);free(ep);free(ev);free(v);free(real);goto done;}
      if(!strcmp(target,"/api/fs/hex")){long off=0,lim=4096;off=query_long_value(q,"offset",0);lim=query_long_value(q,"length",4096);if(off==LONG_MIN||lim==LONG_MIN){fs_leave(ou,og);free(real);error_json(fd,400,"Invalid HEX range");goto done;}if(lim<1)lim=1;if(lim>4096)lim=4096;int f=open(real,O_RDONLY);struct stat st;if(f<0||fstat(f,&st)||!S_ISREG(st.st_mode)){if(f>=0)close(f);fs_leave(ou,og);free(real);error_json(fd,400,"Not a regular file");goto done;}if(off<0)off=0;if(off>st.st_size){close(f);fs_leave(ou,og);free(real);char er[128];snprintf(er,sizeof er,"{\"error\":\"Offset is beyond end of file\",\"size\":%lld}",(long long)st.st_size);json_response(fd,416,er,NULL);goto done;}unsigned char b[4096];lseek(f,off,SEEK_SET);ssize_t n=read(f,b,(size_t)lim);close(f);fs_leave(ou,og);char hex[8193],asc[4097];for(ssize_t i=0;i<n;i++){sprintf(hex+i*2,"%02x",b[i]);asc[i]=(b[i]>=32&&b[i]<=126)?b[i]:'.';}hex[n*2]=0;asc[n]=0;char *ep=json_escape(real),*eh=json_escape(hex),*ea=json_escape(asc);char out[9000];snprintf(out,sizeof out,"{\"path\":%s,\"size\":%lld,\"offset\":%ld,\"length\":%ld,\"hex\":%s,\"ascii\":%s}",ep,(long long)st.st_size,off,(long)n,eh,ea);json_response(fd,200,out,NULL);free(ep);free(eh);free(ea);free(real);goto done;}
      fs_leave(ou,og);free(real);error_json(fd,404,"Not found");goto done;}
    if(!strcmp(method,"GET")&&(!strcmp(target,"/api/fs/download")||!strcmp(target,"/api/fs/media"))){char raw[PATH_MAX];query_value(q,"path",raw,sizeof raw,"");char *safe=path_safe(raw);if(!safe){error_json(fd,400,"Invalid path");goto done;}snprintf(raw,sizeof raw,"%s",safe);free(safe);uid_t ou;gid_t og;if(fs_enter(user,&ou,&og)){error_json(fd,403,"Unable to apply account permissions");goto done;}struct stat st;if(stat(raw,&st)||!S_ISREG(st.st_mode)){fs_leave(ou,og);error_json(fd,400,"Not a regular file");goto done;}int f=open(raw,O_RDONLY);fs_leave(ou,og);if(f<0){error_json(fd,400,"Cannot open file");goto done;}int media=!strcmp(target,"/api/fs/media");off_t begin=0,end=st.st_size?st.st_size-1:0;int status=200;const char *rh=strcasestr(head,"\nRange:");if(media&&rh){rh=strchr(rh,':')+1;while(*rh==' ')rh++;int bad=0;if(strncasecmp(rh,"bytes=",6))bad=1;rh+=bad?0:6;char range[128]={0};if(!bad){size_t rn=strcspn(rh,"\r\n");if(rn>=sizeof range)bad=1;else{memcpy(range,rh,rn);range[rn]=0;}}char *dash=bad?NULL:strchr(range,'-');if(!dash||strchr(dash+1,','))bad=1;if(!bad){*dash=0;if(*range){char *ep;long long first=strtoll(range,&ep,10);if(ep==range||*ep||first<0)bad=1;else{begin=(off_t)first;if(dash[1]){long long last=strtoll(dash+1,&ep,10);if(ep==dash+1||*ep||last<0)bad=1;else end=(off_t)last;}else end=st.st_size-1;}}else{char *ep;long long suffix=strtoll(dash+1,&ep,10);if(ep==dash+1||*ep||suffix<=0)bad=1;else{begin=st.st_size>suffix?st.st_size-suffix:0;end=st.st_size-1;}}}if(!bad&&(st.st_size==0||begin>=st.st_size||end<begin))bad=1;if(bad){close(f);char ex[128];snprintf(ex,sizeof ex,"Content-Range: bytes */%lld\r\n",(long long)st.st_size);response(fd,416,"text/plain","",0,ex);goto done;}if(end>=st.st_size)end=st.st_size-1;status=206;}char *name=strrchr(raw,'/');name=name?name+1:raw;char safe_name[NAME_MAX+1];size_t nn=0;for(size_t z=0;name[z]&&nn<NAME_MAX;z++)if(name[z]!='"')safe_name[nn++]=name[z];safe_name[nn]=0;const char *type=mime_type(raw);char extra[1024];if(media)snprintf(extra,sizeof extra,"Accept-Ranges: bytes\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n");else{char *quoted=rfc5987_quote(safe_name);snprintf(extra,sizeof extra,"Content-Disposition: attachment; filename*=UTF-8''%s\r\n",quoted?quoted:"");free(quoted);}char cr[128]="";if(status==206)snprintf(cr,sizeof cr,"Content-Range: bytes %lld-%lld/%lld\r\n",(long long)begin,(long long)end,(long long)st.st_size);char hh[1024];off_t length=st.st_size?end-begin+1:0;int hz=snprintf(hh,sizeof hh,"HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nConnection: close\r\n%s%s\r\n",status,status==206?"Partial Content":"OK",type,(long long)length,extra,cr);send_all(fd,hh,(size_t)hz);lseek(f,begin,SEEK_SET);char chunk[65536];off_t left=length;while(left>0){size_t want=left>(off_t)sizeof chunk?sizeof chunk:(size_t)left;ssize_t got=read(f,chunk,want);if(got<=0||send_all(fd,chunk,(size_t)got))break;left-=got;}close(f);goto done;}
    if(!strcmp(method,"POST")){
      if(!strcmp(target,"/api/settings")){const char*keys[]={"color_rw","color_ro","color_system"};const char*defs[]={"#91a0b2","#ffb15c","#ff9f43"};char colors[3][16];long fonts[3]={16,14,16};const char*fk[]={"font_base","font_labels","font_buttons"};for(int i=0;i<3;i++){if(json_string_value(body,keys[i],colors[i],sizeof colors[i])){if(json_has_key(body,keys[i])){error_json(fd,400,"Invalid color value");goto done;}snprintf(colors[i],sizeof colors[i],"%s",defs[i]);}if(strlen(colors[i])!=7||colors[i][0]!='#'){error_json(fd,400,"Invalid color value");goto done;}for(int k=1;k<7;k++)if(!isxdigit((unsigned char)colors[i][k])){error_json(fd,400,"Invalid color value");goto done;}}for(int i=0;i<3;i++){fonts[i]=json_long_value(body,fk[i],fonts[i]);if(fonts[i]<12||fonts[i]>24){error_json(fd,400,"Font size must be between 12 and 24");goto done;}}char out[512];snprintf(out,sizeof out,"{\"ok\":true,\"settings\":{\"color_rw\":\"%s\",\"color_ro\":\"%s\",\"color_system\":\"%s\",\"font_base\":%ld,\"font_labels\":%ld,\"font_buttons\":%ld}}",colors[0],colors[1],colors[2],fonts[0],fonts[1],fonts[2]);char file[512];snprintf(file,sizeof file,"{\"color_rw\":\"%s\",\"color_ro\":\"%s\",\"color_system\":\"%s\",\"font_base\":%ld,\"font_labels\":%ld,\"font_buttons\":%ld}\n",colors[0],colors[1],colors[2],fonts[0],fonts[1],fonts[2]);mkdir_p("/usr/data/opencreator/commander",0755);if(write_atomic("/usr/data/opencreator/commander/settings.json",file,strlen(file),0600)){error_json(fd,400,"Cannot save settings");goto done;}json_response(fd,200,out,NULL);goto done;}
      if(!strcmp(target,"/api/editor-window")){char x[32],y[32],w[32],h[32];const char *kk[]={"x","y","width","height"};char *vv[]={x,y,w,h};for(int i=0;i<4;i++){double dv=json_double_value(body,kk[i],NAN);if(!isfinite(dv)||dv<-10000||dv>10000){error_json(fd,400,"Editor window geometry out of range");goto done;}long v=python_round(dv);snprintf(vv[i],32,"%ld",v);}if(atoi(w)<420||atoi(h)<300){error_json(fd,400,"Editor window is too small");goto done;}char out[256];snprintf(out,sizeof out,"{\"x\":%s,\"y\":%s,\"width\":%s,\"height\":%s}\n",x,y,w,h);mkdir_p("/usr/data/opencreator/commander",0755);if(write_atomic("/usr/data/opencreator/commander/editor-window.json",out,strlen(out),0600)){error_json(fd,400,"Cannot save editor window geometry");goto done;}json_response(fd,200,"{\"ok\":true}",NULL);goto done;}
      if(!strcmp(target,"/api/fs/protect")||!strcmp(target,"/api/fs/unprotect")){char p[PATH_MAX];if(json_string_value(body,"path",p,sizeof p)||!*p){error_json(fd,400,"Missing path");goto done;}int prc=save_protection(p,!strcmp(target,"/api/fs/protect"));if(prc){error_json(fd,400,prc==-2?"The filesystem root cannot be protected":prc==-3?"This system file is permanently protected":"Cannot save path protection");goto done;}char pf[256];protection_json(p,pf,sizeof pf);char out[512];snprintf(out,sizeof out,"{\"ok\":true,\"protection\":{%s}}",pf);json_response(fd,200,out,NULL);goto done;}
      if(strcmp(target,"/api/fs/mkdir")&&strcmp(target,"/api/fs/rename")&&strcmp(target,"/api/fs/delete")&&strcmp(target,"/api/fs/move")&&strcmp(target,"/api/fs/chmod")){error_json(fd,404,"Not found");goto done;}
      uid_t ou;gid_t og;if(fs_enter(user,&ou,&og)){error_json(fd,403,"Unable to apply account permissions");goto done;}char p[PATH_MAX]={0},n[PATH_MAX]={0},p2[PATH_MAX]={0};int rc=-1;
      if(!strcmp(target,"/api/fs/mkdir")){json_string_value(body,"path",p,sizeof p);if(!*p)strcpy(p,"/");if(normalize_into(p,p)){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}json_string_value(body,"name",n,sizeof n);{char *bn=strrchr(n,'/');if(bn)memmove(n,bn+1,strlen(bn+1)+1);}if(!*n||!strcmp(n,".")||!strcmp(n,"..")){fs_leave(ou,og);error_json(fd,400,"Invalid directory name");goto done;}if(path_join(p2,sizeof p2,p,n))errno=ENAMETOOLONG;else if(!ensure_mutable(p,0)&&!ensure_mutable(p2,0))rc=mkdir(p2,0777);}
      else if(!strcmp(target,"/api/fs/rename")){json_string_value(body,"path",p,sizeof p);if(normalize_into(p,p)){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}json_string_value(body,"name",n,sizeof n);{char *bn=strrchr(n,'/');if(bn)memmove(n,bn+1,strlen(bn+1)+1);}char *slash=strrchr(p,'/');if(!*n||!slash){fs_leave(ou,og);error_json(fd,400,"Invalid name");goto done;}size_t z=(size_t)(slash-p);char parent[PATH_MAX];if(z>=sizeof parent)z=sizeof parent-1;memcpy(parent,p,z);parent[z]=0;if(!*parent)strcpy(parent,"/");if(path_join(p2,sizeof p2,parent,n))errno=ENAMETOOLONG;else if(!ensure_mutable(p,1)&&!ensure_mutable(p2,0))rc=rename(p,p2);}
      else if(!strcmp(target,"/api/fs/delete")){json_string_value(body,"path",p,sizeof p);if(normalize_into(p,p)){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}if(!strcmp(p,"/"))errno=EBUSY;else if(!ensure_mutable(p,1))rc=remove_tree(p);}
      else if(!strcmp(target,"/api/fs/move")){char src[PATH_MAX]={0},dst[PATH_MAX]="/";json_string_value(body,"source",src,sizeof src);json_string_value(body,"destination",dst,sizeof dst);if(normalize_into(src,src)||normalize_into(dst,dst)){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}char *basep=strrchr(src,'/');if(path_join(p2,sizeof p2,dst,basep?basep+1:src))errno=ENAMETOOLONG;else if(!ensure_mutable(src,1)&&!ensure_mutable(dst,0)&&!ensure_mutable(p2,0))rc=rename(src,p2);}
      else if(!strcmp(target,"/api/fs/chmod")){json_string_value(body,"path",p,sizeof p);if(normalize_into(p,p)){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}json_scalar_string(body,"mode",n,sizeof n,"644");char *end;long mode=strtol(n,&end,8);if(*n&&!*end&&mode>=0&&mode<=07777){if(!ensure_mutable(p,1))rc=chmod(p,(mode_t)mode);}else errno=EINVAL;}
      fs_leave(ou,og);if(rc){error_json(fd,400,errno==EPERM?"This path is protected in OpenCreator Commander":(errno?strerror(errno):"Operation failed"));goto done;}json_response(fd,200,"{\"ok\":true}",NULL);goto done;
    }
    if(!strcmp(method,"PUT")){
      if(strcmp(target,"/api/fs/write")&&strcmp(target,"/api/fs/upload")){error_json(fd,404,"Not found");goto done;}
      uid_t ou;gid_t og;if(fs_enter(user,&ou,&og)){error_json(fd,403,"Unable to apply account permissions");goto done;}char raw[PATH_MAX]={0},name[PATH_MAX]={0},dest[PATH_MAX]={0};int rc=-1;
      if(!strcmp(target,"/api/fs/write")){query_value(q,"path",raw,sizeof raw,"");if(!valid_utf8((unsigned char*)body,(size_t)clen)){fs_leave(ou,og);error_json(fd,400,"Request body is not valid UTF-8");goto done;}if(normalize_into(raw,raw)){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}if(clen>2*1024*1024){fs_leave(ou,og);error_json(fd,400,"File is larger than the 2 MB editor limit");goto done;}if(!ensure_mutable(raw,1)){int f=open(raw,O_WRONLY|O_CREAT|O_TRUNC,0666);if(f>=0){rc=write_all_fd(f,body,(size_t)clen);close(f);}}}
      else if(!strcmp(target,"/api/fs/upload")){query_value(q,"dir",raw,sizeof raw,"/");if(normalize_into(raw,raw)){fs_leave(ou,og);error_json(fd,400,"Invalid path");goto done;}query_value(q,"name",name,sizeof name,"");{char *bn=strrchr(name,'/');if(bn)memmove(name,bn+1,strlen(bn+1)+1);}if(!*name||!strcmp(name,".")||!strcmp(name,"..")){fs_leave(ou,og);error_json(fd,400,"Invalid filename");goto done;}if(path_join(dest,sizeof dest,raw,name)){fs_leave(ou,og);error_json(fd,400,"Path too long");goto done;}if(!ensure_mutable(raw,0)&&!ensure_mutable(dest,0)){char tmp[PATH_MAX];char suffix[96],random_token[65];token_make(random_token);snprintf(suffix,sizeof suffix,".oc-upload-%.32s",random_token);size_t dl=strlen(dest);if(dl+strlen(suffix)>=sizeof tmp){fs_leave(ou,og);error_json(fd,400,"Path too long");goto done;}strcpy(tmp,dest);strcat(tmp,suffix);int f=open(tmp,O_WRONLY|O_CREAT|O_TRUNC,0644);if(f>=0){rc=write_all_fd(f,body,(size_t)clen);fsync(f);close(f);if(!rc)rc=rename(tmp,dest);if(rc)unlink(tmp);}}}
      fs_leave(ou,og);if(rc){error_json(fd,400,errno?strerror(errno):"Operation blocked by path protection");goto done;}char out[128];snprintf(out,sizeof out,"{\"ok\":true,\"size\":%ld}",clen);json_response(fd,200,out,NULL);goto done;
    }
    error_json(fd,404,"Not found");
done: free(body);
}
struct client_ctx { int fd; char peer[INET_ADDRSTRLEN]; const char *base; };
static void *client_worker(void *arg){struct client_ctx *c=arg;handle_client(c->fd,c->peer,c->base);close(c->fd);free(c);return NULL;}
static int cmd_serve(const char *base){if(geteuid()!=0)die("OpenCreator Commander must run as root");char cfg[PATH_MAX];snprintf(cfg,sizeof cfg,"/usr/data/opencreator/commander/config.json");size_t n;char *j=read_file(cfg,&n);if(!j)die("Commander is not configured; run install.sh first");long port=json_long_value(j,"port",8766);free(j);if(port<1||port>65535)die("invalid port");int s=socket(AF_INET,SOCK_STREAM,0);if(s<0)die("socket: %s",strerror(errno));int one=1;setsockopt(s,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr.s_addr=INADDR_ANY};if(bind(s,(struct sockaddr*)&a,sizeof a)||listen(s,32))die("listen: %s",strerror(errno));fprintf(stderr,"OpenCreator Commander native listening on 0.0.0.0:%ld\n",port);log_message("starting on 0.0.0.0:%ld; LAN allow-list enabled",port);for(;;){struct sockaddr_in peer;socklen_t z=sizeof peer;int c=accept(s,(struct sockaddr*)&peer,&z);if(c<0){if(errno==EINTR)continue;continue;}struct client_ctx *ctx=calloc(1,sizeof *ctx);if(!ctx){close(c);continue;}ctx->fd=c;ctx->base=base;inet_ntop(AF_INET,&peer.sin_addr,ctx->peer,sizeof ctx->peer);pthread_t th;if(pthread_create(&th,NULL,client_worker,ctx)){close(c);free(ctx);}else pthread_detach(th);}return 0;}


#define MAX_PLUGINS 512
struct plugin_row {char id[256],name[512],version[128],description[2048],url[2048],raw_url[2048],commit[64],state[64],update[32];int installed,catalog,other,dirty;};
static int plugin_row_cmp(const void *aa,const void *bb){const struct plugin_row*a=aa,*b=bb;return strcmp(a->id,b->id);}
static void clean_url(char *u){char *p=strstr(u,"://");if(p){char *at=strchr(p+3,'@');char *slash=strchr(p+3,'/');if(at&&(!slash||at<slash))memmove(p+3,at+1,strlen(at+1)+1);}}
static void norm_url(char *u){clean_url(u);for(char*p=u;*p;p++)*p=(char)tolower((unsigned char)*p);size_t n=strlen(u);while(n&&u[n-1]=='/')u[--n]=0;if(n>=4&&!strcmp(u+n-4,".git"))u[n-4]=0;}
/* The catalog oc-plugin downloads from the plugin-catalog repository (at boot and at every search or install)
   is kept in the plugins folder; the copies shipped with OpenCreator are older, only a fallback. */
static const char *const catalog_files[]={"/usr/data/opencreator/plugins/.catalog.json","/usr/data/opencreator/opencreator-fs/fs/usr/data/opencreator/plugin-manager/catalog.json","/usr/data/opencreator/plugin-manager/catalog.json"};
static int catalog_rows_from(const char *path,struct plugin_row *rows){size_t n;char *j=read_file(path,&n);if(!j)return -1;char *p=strstr(j,"\"plugins\"");if(!p||(p=strchr(p,'['))==NULL){free(j);return -1;}size_t i=(size_t)(p-j)+1;int count=0;while(j[i]&&count<MAX_PLUGINS){ws(j,&i);if(j[i]==']')break;size_t a=i;if(value_end(j,&i))break;size_t z=i-a;if(z>0&&z<8192){char *obj=strndup(j+a,z);struct plugin_row *r=&rows[count];if(!field_string(obj,"id",r->id,sizeof r->id)){field_string(obj,"name",r->name,sizeof r->name);field_string(obj,"description",r->description,sizeof r->description);field_string(obj,"url",r->url,sizeof r->url);r->catalog=1;count++;}free(obj);}ws(j,&i);if(j[i]==',')i++;else break;}free(j);return count;}
static int catalog_rows(struct plugin_row *rows){for(size_t i=0;i<sizeof catalog_files/sizeof *catalog_files;i++){int c=catalog_rows_from(catalog_files[i],rows);if(c>0)return c;}return -1;}
static void get_plugin_state(char states[MAX_PLUGINS][320]){char out[20000]={0};char *av[]={"/opt/bin/oc-plugin","list",NULL};if(run_capture_quiet(av,30,out,sizeof out))return;char *save=NULL;for(char *line=strtok_r(out,"\n",&save);line;line=strtok_r(NULL,"\n",&save)){char id[256],a[64],b[64];int n=sscanf(line,"%255s %63s %63s",id,a,b);if(n>=3){int idx=0;while(idx<MAX_PLUGINS&&states[idx][0])idx++;if(idx<MAX_PLUGINS)snprintf(states[idx],320,"%s %s",id,!strcmp(a,"BROKEN")?"BROKEN":(n>=3?b:a));}}}
static void get_plugin_state_report(char states[MAX_PLUGINS][320]){char out[20000]={0};char *av[]={"/opt/bin/oc-plugin","list",NULL};if(run_capture_quiet(av,30,out,sizeof out))return;char *save=NULL;for(char *line=strtok_r(out,"\n",&save);line;line=strtok_r(NULL,"\n",&save)){char id[256],a[64],b[64];int n=sscanf(line,"%255s %63s %63s",id,a,b);if(n>=2){int idx=0;while(idx<MAX_PLUGINS&&states[idx][0])idx++;if(idx<MAX_PLUGINS)snprintf(states[idx],320,"%s %s",id,!strcmp(a,"BROKEN")?"BROKEN":(n>=3?b:"?"));}}}
static int git_capture(const char *dir,const char *a,const char *b,const char *c,const char *d,char *out,size_t cap){char *av[10];int n=0;av[n++]="git";av[n++]="--no-optional-locks";av[n++]="-C";av[n++]=(char*)dir;if(a)av[n++]=(char*)a;if(b)av[n++]=(char*)b;if(c)av[n++]=(char*)c;if(d)av[n++]=(char*)d;av[n]=NULL;int rc=run_capture_quiet(av,30,out,cap);if(rc&&cap)out[0]=0;else{size_t n=strlen(out);while(n&&isspace((unsigned char)out[n-1]))out[--n]=0;size_t i=0;while(out[i]&&isspace((unsigned char)out[i]))i++;if(i)memmove(out,out+i,strlen(out+i)+1);}return rc;}
static void build_plugin_rows(struct plugin_row *rows,int *cat_count,int *installed_count,int check){*cat_count=catalog_rows(rows);if(*cat_count<0)*cat_count=0;if(*cat_count>1)qsort(rows,(size_t)*cat_count,sizeof *rows,plugin_row_cmp);char states[MAX_PLUGINS][320]={0};get_plugin_state(states);char pdir[]="/usr/data/opencreator/plugins";DIR*d=opendir(pdir);*installed_count=0;if(!d)return;struct dirent*de;while((de=readdir(d))&&*installed_count<MAX_PLUGINS){if(de->d_name[0]=='.')continue;char dir[PATH_MAX],meta[PATH_MAX];snprintf(dir,sizeof dir,"%s/%s",pdir,de->d_name);struct stat st;if(stat(dir,&st)||!S_ISDIR(st.st_mode))continue;if(path_join(meta,sizeof meta,dir,"opencreator-plugin.json"))continue;size_t n;char *j=read_file(meta,&n);struct plugin_row r={0};snprintf(r.id,sizeof r.id,"%s",de->d_name);if(j){field_string(j,"id",r.id,sizeof r.id);field_string(j,"name",r.name,sizeof r.name);field_string(j,"version",r.version,sizeof r.version);field_string(j,"description",r.description,sizeof r.description);free(j);}if(!r.version[0])strcpy(r.version,"?");r.installed=1;for(int k=0;k<MAX_PLUGINS;k++)if(states[k][0]){char sid[256],sv[64];if(sscanf(states[k],"%255s %63s",sid,sv)==2&&!strcmp(sid,r.id)){snprintf(r.state,sizeof r.state,"%s",sv);break;}}if(!r.state[0])strcpy(r.state,"?");for(int k=0;k<*cat_count;k++)if(!strcmp(rows[k].id,r.id)){r.catalog=1;if(!r.name[0])snprintf(r.name,sizeof r.name,"%s",rows[k].name);if(!r.description[0])snprintf(r.description,sizeof r.description,"%s",rows[k].description);break;}if(!r.name[0])snprintf(r.name,sizeof r.name,"%s",r.id);
      char v[4096]={0};int repo=0;char gd[PATH_MAX];if(path_join(gd,sizeof gd,dir,".git"))continue;struct stat gst;repo=!stat(gd,&gst)&&S_ISDIR(gst.st_mode);if(repo){git_capture(dir,"remote","get-url","origin",NULL,v,sizeof v);snprintf(r.raw_url,sizeof r.raw_url,"%s",v);snprintf(r.url,sizeof r.url,"%s",v);clean_url(r.url);git_capture(dir,"rev-parse","HEAD",NULL,NULL,v,sizeof v);if(*v)snprintf(r.commit,sizeof r.commit,"%.40s",v);git_capture(dir,"status","--porcelain","--untracked-files=no",NULL,v,sizeof v);r.dirty=*v!=0;
        if(check){strcpy(r.update,"unknown");char branch[256]={0};git_capture(dir,"rev-parse","--abbrev-ref","HEAD",NULL,v,sizeof v);snprintf(branch,sizeof branch,"%s",v);if(*r.url&&*branch){char *av[]={"git","--no-optional-locks","-C",dir,"ls-remote","origin",NULL,NULL};char ref[320];snprintf(ref,sizeof ref,"refs/heads/%s",branch);av[5]=ref;run_capture_quiet(av,30,v,sizeof v);char remote[80]={0};sscanf(v,"%79s",remote);if(*remote&&*r.commit){if(!strcmp(remote,r.commit))strcpy(r.update,"ok");else{char *rv[]={"git","--no-optional-locks","-C",dir,"rev-list","HEAD",NULL};run_capture_quiet(rv,30,v,sizeof v);if(strstr(v,remote))strcpy(r.update,"ahead");else strcpy(r.update,"update");}}}}
      }
      for(int k=0;k<*cat_count;k++)if(!strcmp(rows[k].id,r.id)){char a[2048],b[2048];snprintf(a,sizeof a,"%s",r.url);snprintf(b,sizeof b,"%s",rows[k].url);norm_url(a);norm_url(b);r.other=*a&&*b&&strcmp(a,b);break;}
      /* Installed entries are stored after catalog entries in a separate compact region. */
      rows[*cat_count+*installed_count]=r;(*installed_count)++;
    }closedir(d);if(*installed_count>1)qsort(rows+*cat_count,(size_t)*installed_count,sizeof *rows,plugin_row_cmp);
    for(int k=0;k<*cat_count;k++){int found=0;for(int j=*cat_count;j<*cat_count+*installed_count;j++)if(!strcmp(rows[k].id,rows[j].id)){found=1;break;}if(!found){/* catalog row remains as an uninstalled item */}}
}
static void append_json(char **buf,size_t *used,size_t *cap,const char *fmt,...){for(;;){if(*cap-*used<1024){size_t nc=*cap?*cap*2:16384;char *p=realloc(*buf,nc);if(!p)return;*buf=p;*cap=nc;}va_list ap;va_start(ap,fmt);int n=vsnprintf(*buf+*used,*cap-*used,fmt,ap);va_end(ap);if(n<0)return;if((size_t)n<*cap-*used){*used+=(size_t)n;return;}size_t nc=*cap+(size_t)n+1024;char*p=realloc(*buf,nc);if(!p)return;*buf=p;*cap=nc;}}
static void api_emit_row(char **out,size_t *used,size_t *cap,struct plugin_row *r,int check,int *first){char short_commit[8];snprintf(short_commit,sizeof short_commit,"%.7s",r->commit);char *id=json_escape(r->id),*name=json_escape(r->name),*ver=json_escape(r->version),*desc=json_escape(r->description),*url=json_escape(r->url),*state=json_escape(r->state),*commit=json_escape(short_commit),*upd=json_escape(r->update);if(!*first)append_json(out,used,cap,",");*first=0;if(r->installed)append_json(out,used,cap,"{\"id\":%s,\"name\":%s,\"version\":%s,\"description\":%s,\"installed\":true,\"state\":%s,\"catalog\":%s,\"url\":%s,\"commit\":%s,\"update\":%s,\"otherOrigin\":%s,\"dirty\":%s}",id,name,ver,desc,state,r->catalog?"true":"false",url,commit,check?upd:"null",r->other?"true":"false",r->dirty?"true":"false");else append_json(out,used,cap,"{\"id\":%s,\"name\":%s,\"description\":%s,\"installed\":false,\"catalog\":true,\"url\":%s}",id,name,desc,url);free(id);free(name);free(ver);free(desc);free(url);free(state);free(commit);free(upd);}
static int cmd_plugins_api(int argc,char **argv){int check=argc>1&&!strcmp(argv[1],"--check");struct plugin_row *rows=calloc(MAX_PLUGINS*2,sizeof *rows);if(!rows)die("out of memory");int cats=0,installed=0;build_plugin_rows(rows,&cats,&installed,check);char *out=NULL;size_t used=0,cap=0;append_json(&out,&used,&cap,"{\"checked\":%s,\"catalogOk\":%s,\"plugins\":[",check?"true":"false",cats?"true":"false");int first=1;for(int j=0;j<installed;j++)api_emit_row(&out,&used,&cap,&rows[cats+j],check,&first);for(int i=0;i<cats;i++){int found=0;for(int j=0;j<installed;j++)if(!strcmp(rows[i].id,rows[cats+j].id)){found=1;break;}if(!found)api_emit_row(&out,&used,&cap,&rows[i],check,&first);}append_json(&out,&used,&cap,"]}\n");puts(out?out:"{}");free(out);free(rows);return 0;}
static int cmd_plugins_report(void){struct plugin_row *rows=calloc(MAX_PLUGINS*2,sizeof *rows);if(!rows)die("out of memory");int cc=catalog_rows(rows);if(cc<0){printf("Catalog cannot be read: %s\n",strerror(errno));free(rows);return 1;}int cats=0,installed=0;build_plugin_rows(rows,&cats,&installed,0);char states[MAX_PLUGINS][320]={0};get_plugin_state_report(states);for(int i=0;i<installed;i++){struct plugin_row *r=&rows[cats+i];strcpy(r->state,"?");for(int k=0;k<MAX_PLUGINS;k++)if(states[k][0]){char id[256],st[64];if(sscanf(states[k],"%255s %63s",id,st)==2&&!strcmp(id,r->id)){snprintf(r->state,sizeof r->state,"%s",st);break;}}}
    int inside=0,outside=0,avail=0;for(int i=0;i<installed;i++)if(rows[cats+i].catalog)inside++;else outside++;for(int i=0;i<cats;i++){int found=0;for(int j=0;j<installed;j++)if(!strcmp(rows[i].id,rows[cats+j].id))found=1;if(!found)avail++;}
    printf("\n== Installed, in the catalog (%d) ==\n",inside);for(int i=0;i<installed;i++){struct plugin_row*r=&rows[cats+i];if(r->catalog){printf("  %-28s %-8s %s",r->id,r->version,r->state);if(r->raw_url[0]){for(int k=0;k<cats;k++)if(!strcmp(rows[k].id,r->id)){char a[2048],b[2048];snprintf(a,sizeof a,"%s",r->raw_url);snprintf(b,sizeof b,"%s",rows[k].url);for(char*p=a;*p;p++)*p=(char)tolower((unsigned char)*p);for(char*p=b;*p;p++)*p=(char)tolower((unsigned char)*p);size_t al=strlen(a),bl=strlen(b);while(al&&a[al-1]=='/')a[--al]=0;while(bl&&b[bl-1]=='/')b[--bl]=0;if(al>=4&&!strcmp(a+al-4,".git"))a[al-4]=0;if(bl>=4&&!strcmp(b+bl-4,".git"))b[bl-4]=0;if(strcmp(a,b))printf("\n      origin differs from the catalog: %s",r->raw_url);break;}}printf("\n");}}
    printf("\n== Installed, not in the catalog (%d) ==\n",outside);for(int i=0;i<installed;i++){struct plugin_row*r=&rows[cats+i];if(!r->catalog)printf("  %-28s %-8s %s\n      %s\n",r->id,r->version,r->state,r->raw_url[0]?r->raw_url:"local only (no git remote found)");}
    printf("\n== Available, not installed (%d) ==\n",avail);for(int i=0;i<cats;i++){int found=0;for(int j=0;j<installed;j++)if(!strcmp(rows[i].id,rows[cats+j].id))found=1;if(!found)printf("  %-28s %s\n",rows[i].id,rows[i].name);}free(rows);return 0;}

int main(int argc,char **argv){if(argc<2)die("usage: commander serve|navi|plugins-api|plugins-action|plugins-report");if(!strcmp(argv[1],"navi"))return cmd_navi(argc-1,argv+1);if(!strcmp(argv[1],"plugins-action"))return cmd_plugins_action(argc-1,argv+1);if(!strcmp(argv[1],"plugins-api"))return cmd_plugins_api(argc-1,argv+1);if(!strcmp(argv[1],"plugins-report"))return cmd_plugins_report();if(!strcmp(argv[1],"serve")){char cwd[PATH_MAX];snprintf(cwd,sizeof cwd,"%s",argv[0]);char *slash=strrchr(cwd,'/');if(slash)*slash=0;slash=strrchr(cwd,'/');if(slash)*slash=0;return cmd_serve(cwd);}die("unknown command: %s",argv[1]);return 1;}
