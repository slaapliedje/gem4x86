/* JSON, read where it stands: a value is a pointer to its first character. */
#ifndef JSON_H
#define JSON_H
const char *js_start(const char *text);
const char *js_get(const char *object, const char *key);        /* NULL: no object, or nothing by that name */
const char *js_first(const char *array);                        /* NULL: no array, or empty */
const char *js_next(const char *element);                       /* NULL: that was the last */
int  js_text(const char *v, char *b, int size);                 /* a string in plain letters, or a number: 1, or 0 */
long js_num(const char *v);                                     /* also "15"; 0 if it is none */
int  js_true(const char *v);
#endif
