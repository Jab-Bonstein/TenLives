#ifndef TX_OBJ_H
#define TX_OBJ_H
int write_object(const char *path, Out *o);	/* resolves what it can inside o first */
extern int obj_keep_calls;
#endif
