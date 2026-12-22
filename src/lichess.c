// lichess - play chess on lichess.org on a small e-ink touch screen. Made for the M5Stack PaperS3
// (ESP32-S3, held upright, 540x960, black and white) under Linux-on-ESP32-S3. The display and the
// network are one file each (display.h, net.h), so other screens and systems can be added (PORTING.md).
//
// Uses the Lichess Board API with your own personal token (scope "Play games with the board API",
// made at https://lichess.org/account/oauth/token). The token is read from LICHESS_TOKEN, else from
// the file ~/.lichess-token, else from /mnt/lichess-token (the PaperS3's microSD card). It is only
// ever sent to Lichess.
//
// Menu: a time control dropdown (the choice is kept in ~/.lichess-time), play the computer (Stockfish
// level 1-8) or find an opponent (casual) at that time control, or continue a game in progress.
// Lichess's Board API rules: no bullet; blitz against the computer only; seeks rapid or slower. In a game: tap
// one of your pieces, then a square (dots mark where it can go); pawns promote to a queen. RESIGN and
// DRAW ask for a second tap. MENU leaves the game running on Lichess; CONTINUE comes back to it.
// The x at the top right, or q on a keyboard, quits.
//
// Network (net.h): a game keeps one stream open (/api/board/game/stream/ID) plus one for each move
// sent, so the screen answers taps while Lichess replies.
// Testing: LICHESS_URL=http://127.0.0.1:PORT (a stand-in server), LICHESS_DUMP=FILE (picture at exit,
// PGM), LICHESS_SECONDS=N (quit after N s), LICHESS_BENCH=N (time drawing a game, no network).
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "closebtn.h"
#include "display.h"
#include "net.h"
#include "draw.h"
#include "pieces.h"

// ---- chess rules (enough to show legal moves and follow the game) ---------------------------------
// Squares 0..63: a1=0, h1=7, a8=56. Pieces "PNBRQK" white, "pnbrqk" black, 0 empty.
static char bd[64];
static int stm, castle, ep=-1;                   // side to move (0 white), rights (1 K,2 Q,4 k,8 q), en passant square
static int last_from=-1, last_to=-1, nmoves;
static int col(char p){return !p?-1:isupper((unsigned char)p)?0:1;}
static void pos_reset(void) {
    static const char start[]="RNBQKBNRPPPPPPPP................................pppppppprnbqkbnr";
    for(int i=0;i<64;++i)bd[i]=start[i]=='.'?0:start[i];
    stm=0;castle=15;ep=-1;last_from=last_to=-1;nmoves=0;
}
static int on(int r,int f){return r>=0&&r<8&&f>=0&&f<8;}
static const int kn[8][2]={{1,2},{2,1},{2,-1},{1,-2},{-1,-2},{-2,-1},{-2,1},{-1,2}};
static const int kg[8][2]={{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
static int attacked(const char* b,int sq,int by) {   // is sq attacked by side `by`?
    int r=sq/8,f=sq%8;
    int pr=by==0?r-1:r+1;
    for(int df=-1;df<=1;df+=2)if(on(pr,f+df)&&b[pr*8+f+df]==(by?'p':'P'))return 1;
    for(int i=0;i<8;++i){int rr=r+kn[i][0],ff=f+kn[i][1];if(on(rr,ff)&&b[rr*8+ff]==(by?'n':'N'))return 1;}
    for(int i=0;i<8;++i){int rr=r+kg[i][0],ff=f+kg[i][1];if(on(rr,ff)&&b[rr*8+ff]==(by?'k':'K'))return 1;}
    for(int i=0;i<8;++i) {                        // even i: straight lines, odd: diagonals
        int rr=r+kg[i][0],ff=f+kg[i][1];
        while(on(rr,ff)) {
            char p=b[rr*8+ff];
            if(p) {
                if(col(p)==by){char u=(char)toupper((unsigned char)p);if(u=='Q'||(i%2==0?u=='R':u=='B'))return 1;}
                break;
            }
            rr+=kg[i][0];ff+=kg[i][1];
        }
    }
    return 0;
}
// Play a move (UCI squares) on board b. King-onto-own-rook (e1h1) is castling too.
static void play(char* b,int* st,int* cs,int* e,int from,int to,char promo) {
    char p=b[from];int c=col(p),u=toupper((unsigned char)p);
    int row=from/8*8;
    if(u=='K' && b[to] && col(b[to])==c && toupper((unsigned char)b[to])=='R') {   // king to rook
        int ks=to>from;b[to]=0;b[from]=0;
        b[row+(ks?6:2)]=p;b[row+(ks?5:3)]=c?'r':'R';
    } else {
        if(u=='K' && (to-from==2||from-to==2)){int ks=to>from;b[row+(ks?7:0)]=0;b[row+(ks?5:3)]=c?'r':'R';}
        if(u=='P' && to==*e && !b[to] && (to-from)%8)b[to+(c?8:-8)]=0;
        b[to]=p;b[from]=0;
        if(u=='P' && (to/8==7||to/8==0)){char q=promo?promo:'q';b[to]=c?(char)tolower((unsigned char)q):(char)toupper((unsigned char)q);}
    }
    *e=(u=='P' && (to-from==16||from-to==16))?(from+to)/2:-1;
    static const int lose[64]={[0]=2,[4]=3,[7]=1,[56]=8,[60]=12,[63]=4};
    *cs&=~(lose[from]|lose[to]);
    *st^=1;
}
static int king_of(const char* b,int c){for(int i=0;i<64;++i)if(b[i]==(c?'k':'K'))return i;return -1;}
// Legal destinations of the piece on `from` (side to move only).
static int targets(int from,int* to) {
    char p=bd[from];int c=col(p),n=0,cand[32],nc=0;
    if(c!=stm)return 0;
    int r=from/8,f=from%8,u=toupper((unsigned char)p);
    if(u=='P') {
        int d=c?-1:1;
        if(on(r+d,f)&&!bd[(r+d)*8+f]) {
            cand[nc++]=(r+d)*8+f;
            if(r==(c?6:1)&&!bd[(r+2*d)*8+f])cand[nc++]=(r+2*d)*8+f;
        }
        for(int df=-1;df<=1;df+=2)if(on(r+d,f+df)) {
            int s=(r+d)*8+f+df;
            if((bd[s]&&col(bd[s])!=c)||s==ep)cand[nc++]=s;
        }
    } else if(u=='N'||u=='K') {
        const int (*o)[2]=u=='N'?kn:kg;
        for(int i=0;i<8;++i){int rr=r+o[i][0],ff=f+o[i][1];if(on(rr,ff)&&col(bd[rr*8+ff])!=c)cand[nc++]=rr*8+ff;}
        if(u=='K' && from==(c?60:4) && !attacked(bd,from,!c)) {
            int row=c?56:0;
            if((castle&(c?4:1)) && !bd[row+5]&&!bd[row+6] && bd[row+7]==(c?'r':'R')
               && !attacked(bd,row+5,!c)&&!attacked(bd,row+6,!c))cand[nc++]=row+6;
            if((castle&(c?8:2)) && !bd[row+1]&&!bd[row+2]&&!bd[row+3] && bd[row]==(c?'r':'R')
               && !attacked(bd,row+3,!c)&&!attacked(bd,row+2,!c))cand[nc++]=row+2;
        }
    } else {
        for(int i=0;i<8;++i) {
            if((u=='R'&&i%2)||(u=='B'&&i%2==0))continue;
            int rr=r+kg[i][0],ff=f+kg[i][1];
            while(on(rr,ff)) {
                int s=rr*8+ff;
                if(bd[s]){if(col(bd[s])!=c)cand[nc++]=s;break;}
                cand[nc++]=s;rr+=kg[i][0];ff+=kg[i][1];
            }
        }
    }
    for(int i=0;i<nc;++i) {                       // keep the moves that leave our king safe
        char b[64];int st=stm,cs=castle,e=ep;
        memcpy(b,bd,64);play(b,&st,&cs,&e,from,cand[i],0);
        if(!attacked(b,king_of(b,c),!c))to[n++]=cand[i];
    }
    return n;
}
static int sq_parse(const char* s){return s[0]>='a'&&s[0]<='h'&&s[1]>='1'&&s[1]<='8'?(s[1]-'1')*8+(s[0]-'a'):-1;}
static void apply_moves(const char* m) {          // the game's moves, UCI, from the start
    pos_reset();
    while(*m) {
        while(*m==' ')++m;
        if(!*m)break;
        int from=sq_parse(m),to=sq_parse(m+2);
        if(from<0||to<0)break;
        char promo=m[4]&&m[4]!=' '?m[4]:0;
        play(bd,&stm,&castle,&ep,from,to,promo);
        last_from=from;last_to=to;++nmoves;
        m+=promo?5:4;
    }
}

// ---- a little JSON: values by key (Lichess's events are flat enough) -------------------------------
static const char* jval(const char* s,const char* key) {
    char k[40];snprintf(k,sizeof(k),"\"%s\":",key);
    const char* p=strstr(s,k);
    if(!p)return NULL;
    p+=strlen(k);
    while(*p==' ')++p;
    return p;
}
static int jstr(const char* s,const char* key,char* out,size_t n) {
    const char* p=jval(s,key);
    out[0]=0;
    if(!p||*p!='"')return 0;
    size_t k=0;
    for(++p;*p&&*p!='"'&&k<n-1;++p){if(*p=='\\'&&p[1])++p;out[k++]=*p;}
    out[k]=0;
    return 1;
}
static long jnum(const char* s,const char* key,long dflt){const char* p=jval(s,key);return p&&(*p=='-'||isdigit((unsigned char)*p))?strtol(p,NULL,10):dflt;}
static int jtrue(const char* s,const char* key){const char* p=jval(s,key);return p&&!strncmp(p,"true",4);}
// The object after "key": copied out (so lookups inside it stay inside it).
static int jobj(const char* s,const char* key,char* out,size_t n) {
    const char* p=jval(s,key);
    out[0]=0;
    if(!p||*p!='{')return 0;
    int depth=0,instr=0;size_t k=0;
    for(;*p&&k<n-1;++p) {
        out[k++]=*p;
        if(instr){if(*p=='\\'&&p[1]){out[k++]=*++p;}else if(*p=='"')instr=0;continue;}
        if(*p=='"')instr=1;else if(*p=='{')++depth;else if(*p=='}'&&--depth==0)break;
    }
    out[k]=0;
    return 1;
}

// ---- network: net.h (net_curl.c) ------------------------------------------------------------------
static char base_url[200]="https://lichess.org", token[128];

// ---- the app --------------------------------------------------------------------------------------
enum { S_NOTOKEN, S_MENU, S_SEEK, S_GAME } state;
static char me[40], msg[80];
static int level=3;
// Time controls for the dropdown (minutes + seconds a move): blitz first (NBLITZ, the computer only),
// then rapid and classical.
static const int tc_min[]={3,3,5,5, 10,10,15,20,30,30}, tc_inc[]={0,2,0,3, 0,5,10,0,0,20};
#define NTC ((int)(sizeof(tc_min)/sizeof(tc_min[0])))
#define NBLITZ 4
static int tc=5, tc_open;                           // the choice (10+5), and the list shown
static void tc_file(char* p,size_t n){const char* h=getenv("HOME");snprintf(p,n,"%s/.lichess-time",h?h:"/home/root");}
static void tc_load(void){char p[300];tc_file(p,sizeof(p));FILE* f=fopen(p,"r");int m,i;   // "minutes increment"
    if(f){if(fscanf(f,"%d %d",&m,&i)==2)for(int k=0;k<NTC;++k)if(tc_min[k]==m&&tc_inc[k]==i)tc=k;fclose(f);}}
static void tc_save(void){char p[300];tc_file(p,sizeof(p));FILE* f=fopen(p,"w");if(f){fprintf(f,"%d %d\n",tc_min[tc],tc_inc[tc]);fclose(f);}}
static char cont_id[16], cont_name[40];            // a game in progress, from /api/account/playing
static char game_id[16], want_game[16];
static int my_color, flipped;                      // flipped: black at the bottom
static char pname[2][48];                          // white, black: "name (rating)"
static char status[24], winner[8];
static long ptime[2];                              // ms left at the time of the last state
static unsigned long long t_state;                 // when that state came
static int wdraw, bdraw, game_over, pending, confirm;   // confirm: 1 resign, 2 draw (second tap)
static int sel=-1, tg[64], ntg;
static char seek_label[16];
static volatile sig_atomic_t quit;
static int dirty=1;
static char moves_buf[8192];

static unsigned long long now_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (unsigned long long)t.tv_sec*1000ull+(unsigned long long)t.tv_nsec/1000000u;}

static void player(const char* line,const char* key,int c) {
    char o[512],name[40];
    if(!jobj(line,key,o,sizeof(o))){snprintf(pname[c],sizeof(pname[c]),"?");return;}
    long ai=jnum(o,"aiLevel",0),rating=jnum(o,"rating",0);
    if(ai)snprintf(pname[c],sizeof(pname[c]),"Stockfish level %ld",ai);
    else {
        if(!jstr(o,"name",name,sizeof(name)))snprintf(name,sizeof(name),"Anonymous");
        if(rating)snprintf(pname[c],sizeof(pname[c]),"%s (%ld)",name,rating);
        else snprintf(pname[c],sizeof(pname[c]),"%s",name);
        if(me[0] && !strcasecmp(name,me))my_color=c;
    }
}
static void game_state(const char* s) {
    jstr(s,"moves",moves_buf,sizeof(moves_buf));
    ptime[0]=jnum(s,"wtime",ptime[0]);ptime[1]=jnum(s,"btime",ptime[1]);
    t_state=now_ms();
    jstr(s,"status",status,sizeof(status));
    if(!jstr(s,"winner",winner,sizeof(winner)))winner[0]=0;
    wdraw=jtrue(s,"wdraw");bdraw=jtrue(s,"bdraw");
    apply_moves(moves_buf);
    game_over=strcmp(status,"started")&&strcmp(status,"created");
    pending=0;sel=-1;ntg=0;dirty=1;
}
static void on_game_line(char* line) {
    char type[24];jstr(line,"type",type,sizeof(type));
    if(!strcmp(type,"gameFull")) {
        player(line,"white",0);player(line,"black",1);
        char st[sizeof(moves_buf)+512];
        if(jobj(line,"state",st,sizeof(st)))game_state(st);
        flipped=my_color==1;
        snprintf(msg,sizeof(msg),"%s",game_over?"":"");
    } else if(!strcmp(type,"gameState"))game_state(line);
    else if(!strcmp(type,"opponentGone")){snprintf(msg,sizeof(msg),jtrue(line,"gone")?"Opponent left the game":"");dirty=1;}
}
static void on_event_line(char* line) {
    char type[24];jstr(line,"type",type,sizeof(type));
    if(!strcmp(type,"gameStart")) {
        char g[1024];
        if(jobj(line,"game",g,sizeof(g)))jstr(g,"gameId",want_game,sizeof(want_game));
    }
}
static void on_seek_line(char* line){(void)line;}   // keep-alive empty lines only
static void open_game(const char* id) {
    net_close(NET_SEEK);net_close(NET_EVENTS);
    snprintf(game_id,sizeof(game_id),"%s",id);
    char path[80];snprintf(path,sizeof(path),"/api/board/game/stream/%s",id);
    pos_reset();status[0]=winner[0]=0;game_over=0;pending=0;confirm=0;sel=-1;ntg=0;
    pname[0][0]=pname[1][0]=0;ptime[0]=ptime[1]=0;my_color=0;flipped=0;msg[0]=0;
    snprintf(msg,sizeof(msg),"Connecting...");
    net_open(NET_GAME,path,NULL,on_game_line);
    state=S_GAME;dirty=1;
}
static void find_playing(void) {
    cont_id[0]=cont_name[0]=0;
    if(net_request("/api/account/playing?nb=1",NULL)!=200)return;
    char np[2048];
    const char* p=jval(net_reply,"nowPlaying");
    if(!p||*p!='[')return;
    snprintf(np,sizeof(np),"%s",p+1);
    jstr(np,"gameId",cont_id,sizeof(cont_id));
    char o[512];
    if(jobj(np,"opponent",o,sizeof(o))) {
        long ai=jnum(o,"ai",0);
        if(ai)snprintf(cont_name,sizeof(cont_name),"Stockfish %ld",ai);
        else jstr(o,"username",cont_name,sizeof(cont_name));
    }
}
static void to_menu(void) {
    net_close(NET_GAME);net_close(NET_SEEK);net_close(NET_EVENTS);net_close(NET_MOVE);
    state=S_MENU;game_id[0]=0;confirm=0;
    find_playing();
    dirty=1;
}
static void post_game(const char* what,const char* done) {
    char path[120];snprintf(path,sizeof(path),"/api/board/game/%s/%s",game_id,what);
    long code=net_request(path,"");
    if(code!=200){char e[64]="";jstr(net_reply,"error",e,sizeof(e));snprintf(msg,sizeof(msg),"Lichess said no%s%s",e[0]?": ":"",e);}
    else if(done)snprintf(msg,sizeof(msg),"%s",done);
    dirty=1;
}
static char mv_reply[256];
static void on_move_line(char* l){snprintf(mv_reply,sizeof(mv_reply),"%s",l);}
static void draw(void);
static void send_move(int from,int to) {
    char m[8];
    m[0]=(char)('a'+from%8);m[1]=(char)('1'+from/8);m[2]=(char)('a'+to%8);m[3]=(char)('1'+to/8);m[4]=0;
    if(toupper((unsigned char)bd[from])=='P'&&(to/8==7||to/8==0)){m[4]='q';m[5]=0;}
    // Shown at once; the game stream's next state confirms it (or puts the board back).
    play(bd,&stm,&castle,&ep,from,to,m[4]?'q':0);last_from=from;last_to=to;
    pending=1;sel=-1;ntg=0;dirty=1;
    char what[32];snprintf(what,sizeof(what),"move/%s",m);
    char path[120];snprintf(path,sizeof(path),"/api/board/game/%s/%s",game_id,what);
    // Drawn now; sent in the background on the shared connections (the main loop reads the answer),
    // so the screen answers taps while Lichess replies.
    draw();
    mv_reply[0]=0;
    net_open(NET_MOVE,path,"",on_move_line);
}

// ---- drawing --------------------------------------------------------------------------------------
#define BX0 14
#define BY0 78
#define SQ 64
struct button { int x0,y0,x1,y1,id; };
static struct button btn[16];static int nbtn;
enum { B_QUIT=1, B_AI, B_LESS, B_MORE, B_SEEK, B_CONT, B_CANCEL, B_RESIGN, B_DRAW, B_MENU, B_ABORT, B_TIME, B_TC0 };   // B_TC0+i: option i
static void button(int x0,int y0,int x1,int y1,int id,const char* label,int sc,int inv) {
    if(nbtn<16)btn[nbtn++]=(struct button){x0,y0,x1,y1,id};
    if(inv)rect(x0,y0,x1,y1,BLACK);else box(x0,y0,x1,y1,4,BLACK);
    text_c((x0+x1)/2,(y0+y1)/2-4*sc,sc,label,inv?WHITE:BLACK);
}
static int sq_x(int s){int f=s%8;return BX0+(flipped?7-f:f)*SQ;}
static int sq_y(int s){int r=s/8;return BY0+(flipped?r:7-r)*SQ;}
static int in_mask(int t,int x,int y){return x>=0&&x<PIECE_N&&y>=0&&y<PIECE_N&&(piece_mask[t][y][x>>3]>>(7-(x&7))&1);}
// Each piece's pixels, worked out once (the outline test looks at 21 neighbours a pixel, far too
// slow to repeat for every piece on every redraw): 0 = leave, else level+1.
static unsigned char sprite[2][6][PIECE_N][PIECE_N];
static void make_sprites(void) {
    for(int t=0;t<6;++t)for(int y=0;y<PIECE_N;++y)for(int x=0;x<PIECE_N;++x) {
        int in=in_mask(t,x,y),edge=0;
        for(int d=-2;d<=2&&!edge;++d)for(int e=-2;e<=2&&!edge;++e)if(d*d+e*e<=5&&in_mask(t,x+d,y+e)!=in)edge=1;
        sprite[1][t][y][x]=in?BLACK+1:edge?WHITE+1:0;
        sprite[0][t][y][x]=in?(edge?BLACK:WHITE)+1:0;
    }
}
static void draw_piece(char p,int x0,int y0) {
    static const char order[]="PNBRQK";
    int t=(int)(strchr(order,toupper((unsigned char)p))-order),black=col(p)==1;
    for(int y=0;y<PIECE_N;++y)for(int x=0;x<PIECE_N;++x){int v=sprite[black][t][y][x];if(v)px(x0+x,y0+y,v-1);}
}
static void clock_box(int c,int y,int x0) {   // 150 wide from x0
    long t=ptime[c];
    int running=!game_over&&state==S_GAME&&nmoves>=2&&stm==c&&status[0];
    if(running)t-=(long)(now_ms()-t_state);
    if(t<0)t=0;
    char s[16];
    snprintf(s,sizeof(s),"%ld:%02ld",t/60000,(t/1000)%60);   // whole seconds: it redraws once a second
    int x1=x0+150,inv=stm==c&&!game_over;
    if(inv)rect(x0,y,x1,y+52,BLACK);else box(x0,y,x1,y+52,3,BLACK);
    text_c((x0+x1)/2,y+14,3,s,inv?WHITE:BLACK);
}
// Captured pieces, as chess.com shows them: the pieces of the other color missing from the board,
// small, same kinds overlapped, then +N for the player ahead in material (1 3 3 5 9).
static void draw_small_piece(int t,int black,int x0,int y0) {   // 20x20 from the piece masks
    enum { S = 20 };
#define SM(x,y) ((x)>=0&&(x)<S&&(y)>=0&&(y)<S&&in_mask(t,(x)*PIECE_N/S,(y)*PIECE_N/S))
    for(int y=0;y<S;++y)for(int x=0;x<S;++x) {
        if(!SM(x,y))continue;
        int edge=!SM(x-1,y)||!SM(x+1,y)||!SM(x,y-1)||!SM(x,y+1);
        px(x0+x,y0+y,black||edge?BLACK:WHITE);
    }
#undef SM
}
static void draw_captured(int c,int x,int y) {   // what player c has taken
    static const char order[]="PNBRQ";
    static const int init[5]={8,2,2,2,1},val[5]={1,3,3,5,9};
    int have[2][5]={{0}},mat[2]={0,0};
    for(int s=0;s<64;++s){if(!bd[s])continue;const char* k=strchr(order,toupper((unsigned char)bd[s]));if(!k)continue;int t=(int)(k-order),cc=col(bd[s]);have[cc][t]++;mat[cc]+=val[t];}
    int o=!c;
    for(int t=0;t<5;++t) {
        int lost=init[t]-have[o][t];
        if(lost<=0)continue;
        for(int i=0;i<lost;++i){draw_small_piece(t,o==1,x,y);x+=10;}
        x+=12;
    }
    if(mat[c]>mat[o]){char d[16];snprintf(d,sizeof(d),"+%d",mat[c]-mat[o]);text(x+2,y+3,2,d,BLACK,4);}
}
static void draw_game(void) {
    int top=flipped?0:1;                          // the color at the top: the opponent
    text(BX0,22,2,pname[top],BLACK,17);           // short of the clock and the close button
    if(stm==top&&!game_over){int dx=BX0+8+(int)strlen(pname[top])*16+12;if(dx+10<CLOSE_HIT_X0-162)disc(dx,29,6,BLACK);}   // else the black clock says it
    clock_box(top,12,CLOSE_HIT_X0-162);
    draw_captured(top,BX0,44);
    for(int s=0;s<64;++s) {
        int x=sq_x(s),y=sq_y(s),dark=(s/8+s%8)%2==0;
        rect(x,y,x+SQ,y+SQ,dark?LIGHT:WHITE);
        if(s==last_from||s==last_to)box(x+2,y+2,x+SQ-2,y+SQ-2,3,DARK);
        if(s==sel)box(x,y,x+SQ,y+SQ,5,BLACK);
        if(bd[s])draw_piece(bd[s],x+4,y+4);
    }
    for(int i=0;i<ntg;++i) {
        int x=sq_x(tg[i]),y=sq_y(tg[i]);
        if(bd[tg[i]]){for(int k=0;k<12;++k){rect(x,y+k,x+12-k,y+k+1,BLACK);rect(x+SQ-12+k,y+SQ-1-k,x+SQ,y+SQ-k,BLACK);}}
        else{disc(x+SQ/2,y+SQ/2,9,BLACK);disc(x+SQ/2,y+SQ/2,5,DARK);}
    }
    box(BX0-2,BY0-2,BX0+8*SQ+2,BY0+8*SQ+2,2,BLACK);
    for(int f=0;f<8;++f){char c[2]={(char)('a'+(flipped?7-f:f)),0};text(BX0+f*SQ+SQ-10,BY0+8*SQ+4,1,c,BLACK,1);}
    int bot=!top;
    text(BX0,BY0+8*SQ+38,2,pname[bot],BLACK,22);
    if(stm==bot&&!game_over)disc(BX0+8+(int)strlen(pname[bot])*16+12,BY0+8*SQ+45,6,BLACK);
    clock_box(bot,BY0+8*SQ+26,376);
    draw_captured(bot,BX0,BY0+8*SQ+56);
    char line[96];
    if(game_over) {
        const char* why=!strcmp(status,"mate")?"checkmate":!strcmp(status,"resign")?"resignation":
            !strcmp(status,"outoftime")||!strcmp(status,"timeout")?"time":!strcmp(status,"stalemate")?"stalemate":status;
        if(winner[0])snprintf(line,sizeof(line),"%s wins by %s",!strcmp(winner,"white")?"White":"Black",why);
        else if(!strcmp(status,"aborted"))snprintf(line,sizeof(line),"Game aborted");
        else snprintf(line,sizeof(line),"Draw (%s)",why);
    } else if(confirm==1)snprintf(line,sizeof(line),"Tap RESIGN again to resign");
    else if(confirm==2)snprintf(line,sizeof(line),"Tap DRAW again to %s",(my_color?wdraw:bdraw)?"accept":"offer a draw");
    else if(msg[0])snprintf(line,sizeof(line),"%s",msg);
    else if((my_color?wdraw:bdraw))snprintf(line,sizeof(line),"Your opponent offers a draw");
    else if(pending)snprintf(line,sizeof(line),"Sending move...");
    else if(!status[0])snprintf(line,sizeof(line),"Connecting...");
    else snprintf(line,sizeof(line),"%s",stm==my_color?"Your move":"Waiting for your opponent");
    text(BX0,BY0+8*SQ+92,2,line,BLACK,32);
    int y0=860,y1=944;
    if(game_over)button(14,y0,526,y1,B_MENU,"BACK TO MENU",3,0);
    else {
        if(nmoves<2)button(14,y0,176,y1,B_ABORT,"ABORT",3,confirm==1);
        else button(14,y0,176,y1,B_RESIGN,"RESIGN",3,confirm==1);
        button(189,y0,351,y1,B_DRAW,(my_color?wdraw:bdraw)?"ACCEPT":"DRAW",3,confirm==2);
        button(364,y0,526,y1,B_MENU,"MENU",3,0);
    }
}
static void icon_computer(int x,int y) {   // 28x23, top left x, y-3
    for(int yy=-3;yy<15;++yy)for(int xx=x;xx<x+28;++xx)if(yy<-1||yy>12||xx<x+2||xx>x+25)px(xx,y+yy,BLACK);   // screen
    for(int yy=15;yy<18;++yy)for(int xx=x+11;xx<x+17;++xx)px(xx,y+yy,BLACK);                                  // neck
    for(int yy=18;yy<20;++yy)for(int xx=x+5;xx<x+23;++xx)px(xx,y+yy,BLACK);                                   // foot
}
static void icon_globe(int cx,int cy) {   // radius 11: the outline, the equator, a meridian and its ellipse
    for(int yy=-11;yy<=11;++yy)for(int xx=-11;xx<=11;++xx) {
        int d=xx*xx+yy*yy, e=xx*xx*4+yy*yy;
        if(d<=121&&(d>=81||xx==-1||xx==0||yy==-1||yy==0||(e>=100&&e<=144)))px(cx+xx,cy+yy,BLACK);
    }
}
static void draw_menu(void) {
    text(20,22,6,"LICHESS",BLACK,10);
    char line[80];
    snprintf(line,sizeof(line),"signed in as %s",me[0]?me:"?");
    text(22,88,2,line,BLACK,31);
    int y=140;
    if(cont_id[0]) {
        snprintf(line,sizeof(line),"CONTINUE vs %s",cont_name);
        button(20,y,520,y+90,B_CONT,line,strlen(line)>20?2:3,1);y+=110;
    }
    // The time control dropdown: the choice and a down arrow; open, the options below it (and nothing
    // else, so a tap can't reach a button hidden under the list).
    snprintf(line,sizeof(line),"TIME  %d+%d",tc_min[tc],tc_inc[tc]);
    button(20,y,520,y+80,B_TIME,line,3,tc_open);
    for(int r=0;r<12;++r)for(int x=-r;x<=r;++x)px(470+x,y+34+(tc_open?r:12-r),tc_open?WHITE:BLACK);
    y+=96;
    if(tc_open) {   // two columns: blitz (the computer only) and rapid/classical
        // Column heads with what each can be played against: blitz the computer only (Lichess's Board API
        // rule), rapid and classical the computer or an online opponent (a globe).
        text_c(128,y,2,"BLITZ",BLACK);icon_computer(180,y);
        text_c(348,y,2,"RAPID+",BLACK);icon_computer(404,y);icon_globe(456,y+8);
        for(int i=0;i<NTC;++i) {
            int c=i>=NBLITZ, r=c?i-NBLITZ:i, x0=c?280:30, y0=y+30+r*80;
            snprintf(line,sizeof(line),"%d+%d",tc_min[i],tc_inc[i]);
            button(x0,y0,x0+230,y0+68,B_TC0+i,line,3,i==tc);
        }
        return;
    }
    button(20,y,520,y+90,B_AI,"PLAY THE COMPUTER",3,0);
    y+=100;
    button(20,y,120,y+70,B_LESS,"-",4,0);
    snprintf(line,sizeof(line),"LEVEL %d",level);
    text_c(270,y+27,2,line,BLACK);
    button(420,y,520,y+70,B_MORE,"+",4,0);
    y+=100;
    button(20,y,520,y+90,B_SEEK,"FIND OPPONENT",3,0);y+=110;
    if(msg[0])text(22,y,2,msg,BLACK,31);
}
static void draw_seek(void) {
    text(20,22,6,"LICHESS",BLACK,10);
    char line[80];snprintf(line,sizeof(line),"Looking for an opponent");
    text_c(270,380,2,line,BLACK);
    snprintf(line,sizeof(line),"%s, casual",seek_label);
    text_c(270,420,2,line,BLACK);
    if(msg[0])text_c(270,480,2,msg,BLACK);
    button(20,860,520,944,B_CANCEL,"CANCEL",3,0);
}
static void draw_notoken(void) {
    text(20,22,6,"LICHESS",BLACK,10);
    static const char* const l[]={
        "No Lichess token found.","","On lichess.org, make a personal","token at","",
        "  lichess.org/account/","  oauth/token","","with \"Play games with the board","API\" ticked. Save it in a file","named lichess-token on the","microSD card, or as","~/.lichess-token on the board."};
    for(unsigned i=0;i<sizeof(l)/sizeof(l[0]);++i)text(22,120+(int)i*32,2,l[i],BLACK,32);
    if(msg[0])text(22,560,2,msg,BLACK,32);

}
static void ldot(int x,int y,int ink){px(x,y,ink?BLACK:WHITE);}
static void draw(void) {
    nbtn=0;
    btn[nbtn++]=(struct button){CLOSE_HIT_X0,0,CANVAS_W,CLOSE_HIT_Y1,B_QUIT};   // the close button (closebtn.h)
    canvas_clear();
    if(state==S_NOTOKEN)draw_notoken();
    else if(state==S_MENU)draw_menu();
    else if(state==S_SEEK)draw_seek();
    else draw_game();
    close_draw(ldot,0);
    disp_show();
    dirty=0;
}

// ---- input ----------------------------------------------------------------------------------------
static void on_button(int id) {
    char body[160];
    msg[0]=0;
    switch(id) {
    case B_QUIT: quit=1;break;
    case B_TIME: tc_open=!tc_open;break;
    case B_LESS: if(level>1)--level;break;
    case B_MORE: if(level<8)++level;break;
    case B_CONT: if(cont_id[0])open_game(cont_id);break;
    case B_AI: {
        snprintf(body,sizeof(body),"level=%d&clock.limit=%d&clock.increment=%d&color=random",level,tc_min[tc]*60,tc_inc[tc]);
        snprintf(msg,sizeof(msg),"Starting...");draw();
        long code=net_request("/api/challenge/ai",body);
        char id2[16]="";
        if((code==200||code==201)&&jstr(net_reply,"id",id2,sizeof(id2)))open_game(id2);
        else{char e[64]="";jstr(net_reply,"error",e,sizeof(e));snprintf(msg,sizeof(msg),"Could not start: %s",e[0]?e:code?"refused":"no connection");}
        break;
    }
    case B_SEEK: {
        if(tc<NBLITZ){snprintf(msg,sizeof(msg),"Blitz: the computer only");break;}   // Lichess refuses blitz seeks
        int t=tc_min[tc],inc=tc_inc[tc];
        snprintf(seek_label,sizeof(seek_label),"%d+%d",t,inc);
        want_game[0]=0;
        net_open(NET_EVENTS,"/api/stream/event",NULL,on_event_line);   // the game's start comes here
        snprintf(body,sizeof(body),"time=%d&increment=%d&rated=false&color=random",t,inc);
        net_open(NET_SEEK,"/api/board/seek",body,on_seek_line);
        state=S_SEEK;
        break;
    }
    case B_CANCEL: to_menu();break;                 // closing the seek cancels it
    case B_MENU: to_menu();break;
    case B_RESIGN: if(confirm==1){confirm=0;post_game("resign",NULL);}else confirm=1;break;
    case B_ABORT: if(confirm==1){confirm=0;post_game("abort",NULL);}else confirm=1;break;
    case B_DRAW: if(confirm==2){confirm=0;post_game("draw/yes",(my_color?wdraw:bdraw)?NULL:"Draw offered");}else confirm=2;break;
    }
    if(id>=B_TC0&&id<B_TC0+NTC){tc=id-B_TC0;tc_open=0;tc_save();}
    if(id!=B_RESIGN&&id!=B_ABORT&&id!=B_DRAW)confirm=0;
    dirty=1;
}
static void on_board(int s) {
    if(state!=S_GAME||game_over||pending||stm!=my_color||!status[0])return;
    confirm=0;
    for(int i=0;i<ntg;++i)if(tg[i]==s){send_move(sel,s);return;}
    if(bd[s]&&col(bd[s])==my_color&&s!=sel){sel=s;ntg=targets(s,tg);}
    else{sel=-1;ntg=0;}
    dirty=1;
}
static int down_btn=-1, down_sq=-1, touching;
static void touch(int n,int x,int y) {
    if(n>0) {
        if(touching)return;                        // act on the first finger's landing square/button
        touching=1;down_btn=-1;down_sq=-1;
        for(int i=0;i<nbtn;++i)if(x>=btn[i].x0&&x<btn[i].x1&&y>=btn[i].y0-8&&y<btn[i].y1+8)down_btn=btn[i].id;
        if(state==S_GAME&&x>=BX0&&x<BX0+8*SQ&&y>=BY0&&y<BY0+8*SQ) {
            int f=(x-BX0)/SQ,r=7-(y-BY0)/SQ;
            if(flipped){f=7-f;r=7-r;}
            down_sq=r*8+f;
            on_board(down_sq);                     // the board answers on touch, buttons on lift
        }
    } else if(touching) {
        touching=0;
        if(down_btn>=0)on_button(down_btn);
        else if(tc_open){tc_open=0;dirty=1;}        // a tap beside the open list closes it
    }
}
static void key(int c){if(c=='q')quit=1;}

// ---- start --------------------------------------------------------------------------------------
static void read_token(void) {
    const char* e=getenv("LICHESS_TOKEN");
    if(e){snprintf(token,sizeof(token),"%s",e);}
    else {
        char p[300];const char* home=getenv("HOME");
        const char* files[3]={p,"/mnt/lichess-token",NULL};
        snprintf(p,sizeof(p),"%s/.lichess-token",home?home:"/home/root");
        for(int i=0;files[i]&&!token[0];++i){FILE* f=fopen(files[i],"r");if(f){if(!fgets(token,sizeof(token),f))token[0]=0;fclose(f);}}
    }
    size_t n=strlen(token);
    while(n&&isspace((unsigned char)token[n-1]))token[--n]=0;
}
static void on_signal(int s){(void)s;quit=1;}

// A stream ended (net_poll): the slot is already closed.
static void on_done(int s,long code) {
    if(s==NET_GAME) {                      // the game stream ended: game over, or a dropped line
        if(state==S_GAME&&!game_over) {
            snprintf(msg,sizeof(msg),"Reconnecting...");
            char path[80];snprintf(path,sizeof(path),"/api/board/game/stream/%s",game_id);
            sleep(1);net_open(NET_GAME,path,NULL,on_game_line);
        }
        dirty=1;
    } else if(s==NET_SEEK) {               // accepted (the game comes on the event stream) or refused
        if(code!=200&&state==S_SEEK){snprintf(msg,sizeof(msg),"Seek refused (%ld)",code);dirty=1;}
    } else if(s==NET_MOVE) {               // a move was answered
        if(code!=200) {
            char e[64]="";jstr(mv_reply,"error",e,sizeof(e));
            snprintf(msg,sizeof(msg),"Move refused%s%s",e[0]?": ":code?"":": no connection",e);
            apply_moves(moves_buf);pending=0;
        }
        dirty=1;
    } else if(s==NET_EVENTS) {
        if(state==S_SEEK)net_open(NET_EVENTS,"/api/stream/event",NULL,on_event_line);
    }
}

int main(void) {
    const char* e;
    if((e=getenv("LICHESS_URL")))snprintf(base_url,sizeof(base_url),"%s",e);
    unsigned seconds=(e=getenv("LICHESS_SECONDS"))?(unsigned)atoi(e):0;
    read_token();
    if(net_init(base_url,token)<0){fprintf(stderr,"lichess: network setup failed\n");return 1;}

    if(disp_open()<0)return 1;
    signal(SIGINT,on_signal);signal(SIGTERM,on_signal);signal(SIGHUP,on_signal);signal(SIGPIPE,SIG_IGN);
    make_sprites();
    tc_load();
    if((e=getenv("LICHESS_BENCH"))) {   // testing: time drawing a game screen, no network (LICHESS_EPD=/dev/null)
        int n=atoi(e)>0?atoi(e):5;
        state=S_GAME;my_color=0;snprintf(pname[0],sizeof(pname[0]),"PaperS3 (1500)");snprintf(pname[1],sizeof(pname[1]),"Stockfish level 3");
        snprintf(status,sizeof(status),"started");ptime[0]=ptime[1]=600000;
        apply_moves("e2e4 e7e5 g1f3 b8c6 f1c4 g8f6 d2d3 f8c5 e1g1 d7d6");
        unsigned long long t0=now_ms();for(int i=0;i<n;++i){dirty=1;draw();}
        unsigned long long t1=now_ms();on_board(1*8+0);draw();   // tap the a2 pawn: its moves shown
        unsigned long long t2=now_ms();
        fprintf(stderr,"lichess bench: full draw %llu ms (avg of %d), tap a piece + draw %llu ms\n",(t1-t0)/(unsigned)n,n,t2-t1);
        disp_close();return 0;
    }

    if(!token[0])state=S_NOTOKEN;
    else {
        state=S_MENU;
        snprintf(msg,sizeof(msg),"Connecting to Lichess...");draw();msg[0]=0;
        long code=net_request("/api/account",NULL);
        if(code==200)jstr(net_reply,"username",me,sizeof(me));
        else if(code==401){state=S_NOTOKEN;snprintf(msg,sizeof(msg),"Lichess refused the token.");}
        else snprintf(msg,sizeof(msg),code?"Lichess answered %ld":"No connection (Wi-Fi?)",code);
        if(state==S_MENU)find_playing();
        dirty=1;   // the name (or the error) replaces "Connecting to Lichess..." now, not at the next tap
    }
    unsigned long long t0=now_ms(),last_tick=0;
    while(!quit) {
        if(seconds&&now_ms()-t0>=seconds*1000ull)break;
        if(want_game[0]){char id[16];snprintf(id,sizeof(id),"%s",want_game);want_game[0]=0;open_game(id);}
        net_poll(disp_wait_fd(),200,on_done);
        disp_input(touch,key);
        unsigned long long t=now_ms();
        int ticking=state==S_GAME&&!game_over&&nmoves>=2;
        if(ticking&&t-last_tick>=1000u){last_tick=t;dirty=1;}   // each redraw is a panel refresh: once a second
        if(dirty)draw();
    }
    if((e=getenv("LICHESS_DUMP")))disp_dump(e);
    net_cleanup();
    disp_close();
    return 0;
}
