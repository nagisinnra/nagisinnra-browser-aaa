/* Shared HTML helpers: character sets, entities, colour syntaxes and form state.  Layout lives in web_*.c. */
#include "html.h"
#include "gfx.h"
#include "textenc.h"
typedef struct { const char *name; u16 cp; } Ent;
static const Ent ents[]={
{"amp",'&'},{"lt",'<'},{"gt",'>'},{"quot",'"'},{"apos",'\''},{"nbsp",0xA0},{"copy",0xA9},{"reg",0xAE},{"hellip",0x2026},
{"mdash",0x2014},{"ndash",0x2013},{"laquo",0xAB},{"raquo",0xBB},{"bull",0x2022},{"middot",0xB7},{"lsquo",0x2018},{"rsquo",0x2019},
{"ldquo",0x201C},{"rdquo",0x201D},{"yen",0xA5},{"euro",0x20AC},{"larr",0x2190},{"uarr",0x2191},{"rarr",0x2192},{"darr",0x2193},
{"times",0xD7},{"deg",0xB0},{"trade",0x2122},{"para",0xB6},{"sect",0xA7},{"pound",0xA3},{"cent",0xA2},{"plusmn",0xB1},{"frac12",0xBD},
{"agrave",0xE0},{"aacute",0xE1},{"acirc",0xE2},{"atilde",0xE3},{"auml",0xE4},{"aring",0xE5},{"ccedil",0xE7},{"egrave",0xE8},{"eacute",0xE9},
{"ecirc",0xEA},{"euml",0xEB},{"igrave",0xEC},{"iacute",0xED},{"icirc",0xEE},{"iuml",0xEF},{"ntilde",0xF1},{"ograve",0xF2},{"oacute",0xF3},
{"ocirc",0xF4},{"otilde",0xF5},{"ouml",0xF6},{"ugrave",0xF9},{"uacute",0xFA},{"ucirc",0xFB},{"uuml",0xFC},{"szlig",0xDF},{"Auml",0xC4},
{"Ouml",0xD6},{"Uuml",0xDC},{"Eacute",0xC9},{"iexcl",0xA1},{"iquest",0xBF},{"hearts",0x2665},{"check",0x2713},
{0,0}};

/* ---------- charset ---------- */
static int cs_from_name(const char *n){
    if(!strnicmp(n,"utf-8",5)||!strnicmp(n,"utf8",4))return CS_UTF8;
    if(!strnicmp(n,"shift_jis",9)||!strnicmp(n,"shift-jis",9)||!strnicmp(n,"x-sjis",6)||!strnicmp(n,"sjis",4)||!strnicmp(n,"windows-31j",11)||!strnicmp(n,"cp932",5)||!strnicmp(n,"ms932",5))return CS_SJIS;
    if(!strnicmp(n,"euc-jp",6)||!strnicmp(n,"x-euc-jp",8)||!strnicmp(n,"eucjp",5))return CS_EUC;
    if(!strnicmp(n,"iso-8859",8)||!strnicmp(n,"windows-125",11)||!strnicmp(n,"latin",5)||!strnicmp(n,"us-ascii",8))return CS_LATIN1;
    return -1;
}
int html_charset(const u8 *src,int len,const char *ctype){
    const char *c=ctype?stristr(ctype,"charset="):NULL;
    if(c){int r=cs_from_name(c+8+(c[8]=='"'?1:0));if(r>=0)return r;}
    int n=len<3000?len:3000;
    for(int i=0;i+8<n;i++){
        if(!strnicmp((const char*)src+i,"charset=",8)){
            const char *q=(const char*)src+i+8;while(*q=='"'||*q=='\''||*q==' ')q++;
            int r=cs_from_name(q);if(r>=0)return r;
        }
    }
    return text_guess(src,len);
}
static u32 jis2uni(int row,int col){             /* JIS X 0208 row/column via the CP932 table */
    if(row<1||row>94||col<1||col>94)return '?';
    int lead=(row-1)/2+(row<=62?0x81:0xC1),trail=(row&1)?col+0x3F+(col>=64):col+0x9E;
    u32 u=sjis_cp(lead,trail);return u?u:0x3013;
}
/* decode one code point from s[*i..n) */
static u32 dec(const u8 *s,int n,int *i,int cs){
    u32 b=s[*i];
    if(cs==CS_UTF8){
        if(b<0x80){(*i)++;return b;}
        /* decode from a NUL-padded copy so the last character of a buffer is safe */
        char t[8]={0};int have=n-*i;if(have>4)have=4;memcpy(t,s+*i,(u32)have);
        const char *q=t;u32 cp=utf8_next(&q);int used=(int)(q-t);if(used>have)used=have;*i+=used;return cp;
    }
    if(cs==CS_LATIN1){(*i)++;
        if(b>=0x80&&b<0xA0){static const u16 w[32]={0x20AC,'?',0x201A,0x192,0x201E,0x2026,0x2020,0x2021,0x2C6,0x2030,0x160,0x2039,0x152,'?',0x17D,'?','?',0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x2DC,0x2122,0x161,0x203A,0x153,'?',0x17E,0x178};return w[b-0x80];}
        return b;}
    if(cs==CS_EUC){
        if(b==0x8F&&*i+2<n){*i+=3;return 0x3013;}
        if(b==0x8E&&*i+1<n){u32 c=s[*i+1];*i+=2;return (c>=0xA1&&c<=0xDF)?0xFF61+(c-0xA1):'?';}
        if(b>=0xA1&&b<=0xFE&&*i+1<n){u32 c=s[*i+1];*i+=2;return jis2uni((int)b-0xA0,(int)c-0xA0);}
        (*i)++;return b<0x80?b:'?';
    }
    /* Shift_JIS */
    if(b<0x80){(*i)++;return b==0x5C?0x5C:b;}
    if(b>=0xA1&&b<=0xDF){(*i)++;return 0xFF61+(b-0xA1);}
    if(((b>=0x81&&b<=0x9F)||(b>=0xE0&&b<=0xFC))&&*i+1<n){
        u32 u=sjis_cp((int)b,s[*i+1]);*i+=2;return u?u:0x3013;
    }
    (*i)++;return '?';
}

u32 html_decode_char(const u8 *s,int n,int *i,int cs){return dec(s,n,i,cs);}

u32 html_entity(const u8 *s,int n,int *i){   /* s[*i]=='&' */
    int j=*i+1;
    if(j<n&&s[j]=='#'){
        j++;u32 v=0;int hex=0;
        if(j<n&&(s[j]=='x'||s[j]=='X')){hex=1;j++;}
        int any=0;
        while(j<n){u8 c=s[j];int d;
            if(c>='0'&&c<='9')d=c-'0';else if(hex&&c>='a'&&c<='f')d=c-'a'+10;else if(hex&&c>='A'&&c<='F')d=c-'A'+10;else break;
            v=v*(hex?16:10)+(u32)d;any=1;j++;if(v>0x10FFFF)break;}
        if(any){if(j<n&&s[j]==';')j++;*i=j;return v?v:'?';}
        return 0;
    }
    char nm[12];int k=0;
    while(j<n&&k<10&&((s[j]>='a'&&s[j]<='z')||(s[j]>='A'&&s[j]<='Z')||(s[j]>='0'&&s[j]<='9'))){nm[k++]=(char)s[j++];}
    nm[k]=0;
    if(!k)return 0;
    for(const Ent *e=ents;e->name;e++)if(!strcmp(e->name,nm)){if(j<n&&s[j]==';')j++;*i=j;return e->cp;}
    return 0;
}
static const struct { const char *n; u8 r,g,b; } cnames[]={
{"black",0,0,0},{"white",255,255,255},{"red",255,0,0},{"green",0,128,0},{"blue",0,0,255},{"yellow",255,255,0},
{"gray",128,128,128},{"grey",128,128,128},{"silver",192,192,192},{"maroon",128,0,0},{"purple",128,0,128},{"fuchsia",255,0,255},
{"magenta",255,0,255},{"lime",0,255,0},{"olive",128,128,0},{"navy",0,0,128},{"teal",0,128,128},{"aqua",0,255,255},{"cyan",0,255,255},
{"orange",255,165,0},{"pink",255,192,203},{"brown",165,42,42},{"gold",255,215,0},{"crimson",220,20,60},{"darkgreen",0,100,0},
{"darkblue",0,0,139},{"darkred",139,0,0},{"lightgray",211,211,211},{"lightgrey",211,211,211},{"darkgray",169,169,169},{"darkgrey",169,169,169},
{"lightblue",173,216,230},{"lightgreen",144,238,144},{"lightyellow",255,255,224},{"coral",255,127,80},{"tomato",255,99,71},{"orchid",218,112,214},
{"skyblue",135,206,235},{"steelblue",70,130,180},{"whitesmoke",245,245,245},{"beige",245,245,220},{"ivory",255,255,240},{"indigo",75,0,130},
{"violet",238,130,238},{"salmon",250,128,114},{"khaki",240,230,140},{"tan",210,180,140},{"slategray",112,128,144},{"dimgray",105,105,105},
{"royalblue",65,105,225},{"dodgerblue",30,144,255},{"seagreen",46,139,87},{"firebrick",178,34,34},{"chocolate",210,105,30},{"turquoise",64,224,208},
{"lavender",230,230,250},{"mintcream",245,255,250},{"aliceblue",240,248,255},{"snow",255,250,250},{"midnightblue",25,25,112},{"forestgreen",34,139,34},
{"lightpink",255,182,193},{"hotpink",255,105,180},{"deeppink",255,20,147},{"darkorange",255,140,0},{"orangered",255,69,0},{"lightcoral",240,128,128},
{"indianred",205,92,92},{"darkviolet",148,0,211},{"blueviolet",138,43,226},{"mediumpurple",147,112,219},{"plum",221,160,221},{"thistle",216,191,216},
{"darkcyan",0,139,139},{"cadetblue",95,158,160},{"lightseagreen",32,178,170},{"mediumseagreen",60,179,113},{"springgreen",0,255,127},{"chartreuse",127,255,0},
{"lawngreen",124,252,0},{"limegreen",50,205,50},{"yellowgreen",154,205,50},{"olivedrab",107,142,35},{"darkolivegreen",85,107,47},{"goldenrod",218,165,32},
{"darkgoldenrod",184,134,11},{"sandybrown",244,164,96},{"peru",205,133,63},{"sienna",160,82,45},{"saddlebrown",139,69,19},{"rosybrown",188,143,143},
{"wheat",245,222,179},{"bisque",255,228,196},{"linen",250,240,230},{"lightcyan",224,255,255},{"powderblue",176,224,230},{"lightskyblue",135,206,250},
{"deepskyblue",0,191,255},{"cornflowerblue",100,149,237},{"mediumblue",0,0,205},{"darkslateblue",72,61,139},{"slateblue",106,90,205},{"darkslategray",47,79,79},
{"darkslategrey",47,79,79},{"lightslategray",119,136,153},{"gainsboro",220,220,220},{"honeydew",240,255,240},{"azure",240,255,255},{"ghostwhite",248,248,255},
{"oldlace",253,245,230},{"seashell",255,245,238},{"cornsilk",255,248,220},{"lemonchiffon",255,250,205},{"papayawhip",255,239,213},{"peachpuff",255,218,185},
{"mistyrose",255,228,225},{"lavenderblush",255,240,245},{"navajowhite",255,222,173},{"moccasin",255,228,181},{"antiquewhite",250,235,215},{"floralwhite",255,250,240},
{"darkmagenta",139,0,139},{"mediumvioletred",199,21,133},{"palevioletred",219,112,147},{"darkkhaki",189,183,107},{"darksalmon",233,150,122},{"lightsalmon",255,160,122},
{"aquamarine",127,255,212},{"mediumturquoise",72,209,204},{"paleturquoise",175,238,238},{"darkturquoise",0,206,209},{"lightsteelblue",176,196,222},
{"mediumslateblue",123,104,238},{"mediumorchid",186,85,211},{"darkorchid",153,50,204},{"palegreen",152,251,152},{"darkseagreen",143,188,143},
{"greenyellow",173,255,47},{"palegoldenrod",238,232,170},{"burlywood",222,184,135},{"blanchedalmond",255,235,205},{"rebeccapurple",102,51,153},
{"lightgoldenrodyellow",250,250,210},{"mediumspringgreen",0,250,154},{"mediumaquamarine",102,205,170},{"dimgrey",105,105,105},{"slategrey",112,128,144},{"lightslategrey",119,136,153},
{0,0,0,0}};
static int hexv(int c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
static u16 mkc(int r,int g,int b){if(r<0)r=0;if(r>255)r=255;if(g<0)g=0;if(g>255)g=255;if(b<0)b=0;if(b>255)b=255;u16 c=rgb((u8)r,(u8)g,(u8)b);return c?c:1;}
static int isal(int c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z');}
/* parse a colour at s. returns 1 on success (*out=0 means transparent) */
static int col_alpha(const char *p){   /* after the 3 components: is the alpha < 50%?  (we have no blending, so such colours count as transparent) */
    while(*p==' ')p++;
    if(*p==','||*p=='/'){p++;while(*p==' ')p++;}
    if(*p==')'||!*p)return 0;
    int ip=0,fr=0,any=0;while(*p>='0'&&*p<='9'){ip=ip*10+(*p-'0');p++;any=1;}
    if(*p=='.'){p++;if(*p>='0'&&*p<='9'){fr=(*p-'0')*10;p++;if(*p>='0'&&*p<='9')fr+=*p-'0';}}
    if(!any&&!fr)return 0;
    int a=*p=='%'?ip:ip*100+fr;
    return a<50;
}
static const u16 srgb_lin16[256]={0,20,40,60,80,99,119,139,159,179,199,219,241,264,288,313,340,367,396,427,458,491,526,562,599,637,677,718,761,805,851,898,947,997,1048,1101,1156,1212,1270,1330,1391,1453,1517,1583,1651,1720,1790,1863,1937,2013,2090,2170,2250,2333,2418,2504,2592,2681,2773,2866,2961,3058,3157,3258,3360,3464,3570,3678,3788,3900,4014,4129,4247,4366,4488,4611,4736,4864,4993,5124,5257,5392,5530,5669,5810,5953,6099,6246,6395,6547,6700,6856,7014,7174,7335,7500,7666,7834,8004,8177,8352,8528,8708,8889,9072,9258,9445,9635,9828,10022,10219,10417,10619,10822,11028,11235,11446,11658,11873,12090,12309,12530,12754,12980,13209,13440,13673,13909,14146,14387,14629,14874,15122,15371,15623,15878,16135,16394,16656,16920,17187,17456,17727,18001,18277,18556,18837,19121,19407,19696,19987,20281,20577,20876,21177,21481,21787,22096,22407,22721,23038,23357,23678,24002,24329,24658,24990,25325,25662,26001,26344,26688,27036,27386,27739,28094,28452,28813,29176,29542,29911,30282,30656,31033,31412,31794,32179,32567,32957,33350,33745,34143,34544,34948,35355,35764,36176,36591,37008,37429,37852,38278,38706,39138,39572,40009,40449,40891,41337,41785,42236,42690,43147,43606,44069,44534,45002,45473,45947,46423,46903,47385,47871,48359,48850,49344,49841,50341,50844,51349,51858,52369,52884,53401,53921,54445,54971,55500,56032,56567,57105,57646,58190,58737,59287,59840,60396,60955,61517,62082,62650,63221,63795,64372,64952,65535};
static const short cos5_q12[73]={4096,4080,4034,3956,3849,3712,3547,3355,3138,2896,2633,2349,2048,1731,1401,1060,711,357,0,-357,-711,-1060,-1401,-1731,-2048,-2349,-2633,-2896,-3138,-3355,-3547,-3712,-3849,-3956,-4034,-4080,-4096,-4080,-4034,-3956,-3849,-3712,-3547,-3355,-3138,-2896,-2633,-2349,-2048,-1731,-1401,-1060,-711,-357,0,357,711,1060,1401,1731,2048,2349,2633,2896,3138,3355,3547,3712,3849,3956,4034,4080,4096};

/* v41: modern colour syntax in integer maths: oklch() oklab() hwb() color(srgb|display-p3 ..) */
static int cnum_milli(const char **pp,int *pct){   /* number*1000; sets *pct for '%'; units (deg/rad-less) skipped; "none" = 0 */
    const char *p=*pp;while(*p==' ')p++;*pct=0;
    if(!strnicmp(p,"none",4)){*pp=p+4;return 0;}
    int neg=0;if(*p=='-'){neg=1;p++;}else if(*p=='+')p++;
    if(!((*p>='0'&&*p<='9')||*p=='.'))return -2000000;
    int x=0;while(*p>='0'&&*p<='9'){if(x<100000)x=x*10+(*p-'0');p++;}
    int fr=0,fd=0;if(*p=='.'){p++;while(*p>='0'&&*p<='9'){if(fd<3){fr=fr*10+(*p-'0');fd++;}p++;}}
    while(fd<3){fr*=10;fd++;}
    int v=x*1000+fr;
    if(*p=='%'){*pct=1;p++;}else while(isal(*p))p++;
    if(*p==','||*p=='/'){}   /* separators are handled by the caller */
    *pp=p;return neg?-v:v;
}
static int hue_cos_q12(int deg){   /* deg: any integer degrees -> cos in Q12 (linear interpolation of a 5-degree table) */
    deg%=360;if(deg<0)deg+=360;int i=deg/5,f=deg%5;
    return cos5_q12[i]+(cos5_q12[i+1]-cos5_q12[i])*f/5;
}
static u16 oklab_to_col(int L,int a,int b){   /* all Q12 */
    int l_=L+(1623*a>>12)+(884*b>>12);
    int m_=L-(432*a>>12)-(262*b>>12);
    int s_=L-(367*a>>12)-(5290*b>>12);
    #define CUBE(x) ((((x)*(x))>>12)*(x)>>12)
    int l=CUBE(l_),m=CUBE(m_),sc=CUBE(s_);
    #undef CUBE
    int lin[3];
    lin[0]=(16698*l-13549*m+946*sc)>>12;
    lin[1]=(-5195*l+10690*m-1398*sc)>>12;
    lin[2]=(-17*l-2881*m+6994*sc)>>12;
    int o[3];
    for(int k=0;k<3;k++){
        int x=lin[k];if(x<0)x=0;if(x>4096)x=4096;
        int t=x*16;if(t>65535)t=65535;
        int lo=0,hi=255;while(lo<hi){int mid=(lo+hi)/2;if(srgb_lin16[mid]<t)lo=mid+1;else hi=mid;}
        if(lo>0&&(t-srgb_lin16[lo-1])<(srgb_lin16[lo]-t))lo--;
        o[k]=lo;
    }
    return mkc(o[0],o[1],o[2]);
}
static int parse_color_fn(const char *s,u16 *out){
    const char *p;int pc,v[3];
    if(!strnicmp(s,"oklch(",6)||!strnicmp(s,"oklab(",6)){
        int lch=(s[3]=='c'||s[3]=='C');p=s+6;
        for(int k=0;k<3;k++){v[k]=cnum_milli(&p,&pc);if(v[k]==-2000000)return 0;
            if(k==0)v[k]=pc?v[k]/100:v[k];                      /* L: 0..1 (milli) */
            else if(lch&&k==1)v[k]=pc?v[k]*4/1000:v[k];   /* C: 100% = 0.4 */
            else if(!lch)v[k]=pc?v[k]*4/1000:v[k];              /* a,b: 100% = 0.4 */
            while(*p==' ')p++;if(*p==','||*p=='/'){if(*p=='/'&&k<2)return 0;if(*p==',')p++;}
        }
        if(col_alpha(p)){*out=0;return 1;}
        int L=v[0]*4096/1000,a,b;
        if(lch){int C=v[1]*4096/1000;int H=v[2]/1000;a=C*hue_cos_q12(H)>>12;b=C*hue_cos_q12(H-90)>>12;}
        else{a=v[1]*4096/1000;b=v[2]*4096/1000;}
        if(L<0)L=0;if(L>4096)L=4096;
        *out=oklab_to_col(L,a,b);return 1;
    }
    if(!strnicmp(s,"hwb(",4)){
        p=s+4;
        for(int k=0;k<3;k++){v[k]=cnum_milli(&p,&pc);if(v[k]==-2000000)return 0;while(*p==' ')p++;if(*p==','||*p=='/')p++;}
        if(col_alpha(p)){*out=0;return 1;}
        int H=((v[0]/1000%360)+360)%360,W=v[1]/1000,B=v[2]/1000;if(W+B>=100){int g=W*255/(W+B);*out=mkc(g,g,g);return 1;}
        int hh=H*1000/60,md=hh%2000,xx=(1000-(md>1000?md-1000:1000-md));int r1=0,g1=0,b1=0;
        switch(hh/1000){case 0:r1=1000;g1=xx;break;case 1:r1=xx;g1=1000;break;case 2:g1=1000;b1=xx;break;case 3:g1=xx;b1=1000;break;case 4:r1=xx;b1=1000;break;default:r1=1000;b1=xx;break;}
        int sc=100-W-B;
        *out=mkc((r1*255/1000*sc+W*255)/100,(g1*255/1000*sc+W*255)/100,(b1*255/1000*sc+W*255)/100);return 1;
    }
    if(!strnicmp(s,"color(",6)){
        p=s+6;while(*p==' ')p++;while(isal(*p)||*p=='-'||(*p>='0'&&*p<='9'))p++;
        for(int k=0;k<3;k++){v[k]=cnum_milli(&p,&pc);if(v[k]==-2000000)return 0;v[k]=pc?v[k]*255/100000:v[k]*255/1000;while(*p==' ')p++;if(*p==',')p++;}
        if(col_alpha(p)){*out=0;return 1;}
        *out=mkc(v[0],v[1],v[2]);return 1;
    }
    return -1;
}
int html_color(const char *s,u16 *out);
static int parse_color(const char *s,u16 *out){
    while(*s==' ')s++;
    {int r=parse_color_fn(s,out);if(r>=0)return r;}
    if(!strnicmp(s,"light-dark(",11))return parse_color(s+11,out);
    if(!strnicmp(s,"color-mix(",10)){const char *q=s+10;while(*q==' ')q++;if(!strnicmp(q,"in ",3)){q=strchr(q,',');if(!q)return 0;q++;}return parse_color(q,out);}
    if(*s=='#'){
        int n=0;int h[8];while(n<8&&hexv((u8)s[1+n])>=0){h[n]=hexv((u8)s[1+n]);n++;}
        if(n==3){*out=mkc(h[0]*17,h[1]*17,h[2]*17);return 1;}
        if(n==4){if(h[3]*17<128){*out=0;return 1;}*out=mkc(h[0]*17,h[1]*17,h[2]*17);return 1;}
        if(n==6||n==8){if(n==8&&h[6]*16+h[7]<128){*out=0;return 1;}*out=mkc(h[0]*16+h[1],h[2]*16+h[3],h[4]*16+h[5]);return 1;}
        return 0;
    }
    if(!strnicmp(s,"rgb",3)){
        const char *p=s+3;if(*p=='a'||*p=='A')p++;
        if(*p!='(')return 0;p++;
        int v[3];for(int k=0;k<3;k++){
            while(*p==' ')p++;int x=0,any=0;
            while(*p>='0'&&*p<='9'){x=x*10+(*p-'0');p++;any=1;}
            if(!any)return 0;
            if(*p=='.'){p++;while(*p>='0'&&*p<='9')p++;}
            if(*p=='%'){x=x*255/100;p++;}
            v[k]=x;while(*p==' ')p++;if(*p==','||*p=='/')p++;
        }
        if(col_alpha(p)){*out=0;return 1;}
        *out=mkc(v[0],v[1],v[2]);return 1;
    }
    if(!strnicmp(s,"hsl",3)){
        const char *p=s+3;if(*p=='a'||*p=='A')p++;
        if(*p!='(')return 0;p++;
        int v[3];for(int k=0;k<3;k++){
            while(*p==' ')p++;int x=0,any=0;
            while(*p>='0'&&*p<='9'){x=x*10+(*p-'0');p++;any=1;}
            if(!any)return 0;
            while(*p=='.'||(*p>='0'&&*p<='9'))p++;
            while(isal(*p)||*p=='%')p++;
            v[k]=x;while(*p==' ')p++;if(*p==','||*p=='/')p++;
        }
        if(col_alpha(p)){*out=0;return 1;}
        int H=((v[0]%360)+360)%360,S=v[1]>100?100:v[1],L=v[2]>100?100:v[2];
        int cc=(100-(2*L>100?2*L-100:100-2*L))*S/100;          /* chroma in % */
        int hh=H*1000/60;int md=hh%2000;int xx=cc*(1000-(md>1000?md-1000:1000-md))/1000;
        int m=L-cc/2;int r1=0,g1=0,b1=0;
        switch(hh/1000){case 0:r1=cc;g1=xx;break;case 1:r1=xx;g1=cc;break;case 2:g1=cc;b1=xx;break;case 3:g1=xx;b1=cc;break;case 4:r1=xx;b1=cc;break;default:r1=cc;b1=xx;break;}
        *out=mkc((r1+m)*255/100,(g1+m)*255/100,(b1+m)*255/100);return 1;
    }
    if(isal(*s)){
        int l=0;while(isal(s[l])||s[l]=='-')l++;
        if(l==11&&!strnicmp(s,"transparent",11)){*out=0;return 1;}
        for(int i=0;cnames[i].n;i++)if((int)strlen(cnames[i].n)==l&&!strnicmp(s,cnames[i].n,(u32)l)){*out=mkc(cnames[i].r,cnames[i].g,cnames[i].b);return 1;}
    }
    return 0;
}
int html_color(const char *s,u16 *out){return parse_color(s,out);}
HField hfield[HF_MAX];int hnfields;HForm hform[HFORM_MAX];int hnforms;int html_focus=-1;
const char *ext_css;int ext_css_len;
void html_forms_reset(void){memset(hfield,0,sizeof hfield);memset(hform,0,sizeof hform);hnfields=0;hnforms=0;html_focus=-1;}
