// openui_lang — c_api.h
// A stable C99 ABI over the OpenUI Lang 1.0 runtime. Every returned `char*` is a
// NUL-terminated UTF-8 string owned by the caller and released with
// openui_free_string(). Functions that can fail return NULL and set
// openui_last_error().
#ifndef OPENUI_LANG_C_API_H
#define OPENUI_LANG_C_API_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct openui_parser openui_parser;

/* Creates a parser for a LibrarySpec document (the `library.json` format) and the name
 * of the library's root component (NULL when the library declares `root`). */
openui_parser* openui_parser_create(const char* library_json, const char* root_name);

/* Feeds the next chunk. `complete` ends the stream. Returns 1 on success, 0 on failure
 * (see openui_last_error). */
int openui_parser_push(openui_parser* parser, const char* chunk, int complete);

/* Ends the stream and returns the canonical parse result JSON:
 * { root, errors, unresolved, orphans, incomplete, state }. */
char* openui_parser_finish(openui_parser* parser);

/* Evaluates the current program and returns the summarized tree JSON, without the
 * metadata of the parse result. */
char* openui_parser_eval_json(openui_parser* parser);

/* Returns the canonical result JSON of the program parsed so far, without ending the
 * stream: { root, errors, unresolved, orphans, incomplete, state }. */
char* openui_parser_result_json(openui_parser* parser);

/* Applies state written by the host: a JSON object of { "$name": value }. Returns 1 on
 * success, 0 on failure. */
int openui_state_set_json(openui_parser* parser, const char* json);

/* Returns the current state store as a JSON object. */
char* openui_state_get_json(openui_parser* parser);

/* Writes a patch into the current program (language.md §7) and returns the merged
 * program text. */
char* openui_parser_merge_patch(openui_parser* parser, const char* patch);

/* The most recent error message, or NULL. */
const char* openui_last_error(openui_parser* parser);

/* Releases a string returned by this API. NULL is ignored. */
void openui_free_string(char* text);

void openui_parser_destroy(openui_parser* parser);

#ifdef __cplusplus
}
#endif

#endif /* OPENUI_LANG_C_API_H */
