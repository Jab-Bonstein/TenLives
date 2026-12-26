/* what the launcher gives its add-on (/usr/libexec/webtext, loaded into Internet Explorer only: webbridge/text/ie_text.c) */
#define RT_ADDON_VERSION 3
struct rt_addon {
    uint32_t version;
    uint32_t (*find)(const char *name);				/* address of a system function ("_DrawText"), 0 if there is none */
    void (*over)(uint32_t addr, void (*fn)(void));		/* from now on, calls of addr run fn */
    void (*(*orig)(uint32_t addr))(void);			/* what addr ran before */
    void (*call)(uint32_t addr);				/* run it with the registers as they are */
    void (*log)(const char *fmt, ...);
    void *(*alloc)(size_t); void (*free_)(void *);
    int (*open_)(const char *, int, ...); long (*read_)(int, void *, size_t); int (*close_)(int); long long (*size)(int fd);
    void *(*map)(int fd, size_t n);				/* (version 2) the file in memory, to be read only; 0: no */
    void (*enter)(void (*fn)(void));				/* (version 3) run translated code that orig gave, or a piece of it */
};
