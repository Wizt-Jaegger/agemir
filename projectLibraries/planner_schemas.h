#ifndef PLANNER_SCHEMAS_H
#define PLANNER_SCHEMAS_H

/*
 * Draft-07 subset JSON Schemas for Agemir's layered planner and edit-or-full
 * worker replies. Every object schema sets "additionalProperties": false and
 * lists every key of "properties" inside "required" for parity across OpenAI
 * strict mode, Gemini, Anthropic, and Ollama structured outputs. No $defs,
 * oneOf, or anyOf constructs are used.
 */

#define AGEMIR_SPEC_SCHEMA                                                     \
    "{"                                                                        \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"project_name\",\"objectives\",\"tech_stack\",\"rules\","  \
    "\"is_graphical\"],"                                                       \
    "\"properties\":{"                                                         \
    "\"project_name\":{\"type\":\"string\"},"                                  \
    "\"objectives\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},"     \
    "\"tech_stack\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},"     \
    "\"rules\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},"          \
    "\"is_graphical\":{\"type\":\"boolean\"}"                                  \
    "}"                                                                        \
    "}"

#define AGEMIR_ARCHITECTURE_SCHEMA                                             \
    "{"                                                                        \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"files\",\"style_contract\"],"                             \
    "\"properties\":{"                                                         \
    "\"files\":{"                                                              \
    "\"type\":\"array\","                                                      \
    "\"items\":{"                                                              \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"path\",\"responsibility\"],"                               \
    "\"properties\":{"                                                         \
    "\"path\":{\"type\":\"string\"},"                                          \
    "\"responsibility\":{\"type\":\"string\"}"                                 \
    "}"                                                                        \
    "}"                                                                        \
    "},"                                                                       \
    "\"style_contract\":{\"type\":\"string\"}"                                 \
    "}"                                                                        \
    "}"

#define AGEMIR_TASKS_SCHEMA                                                    \
    "{"                                                                        \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"goals\"],"                                                \
    "\"properties\":{"                                                         \
    "\"goals\":{"                                                              \
    "\"type\":\"array\","                                                      \
    "\"items\":{"                                                              \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"name\",\"tasks\"],"                                       \
    "\"properties\":{"                                                         \
    "\"name\":{\"type\":\"string\"},"                                          \
    "\"tasks\":{"                                                              \
    "\"type\":\"array\","                                                      \
    "\"items\":{"                                                              \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"description\",\"kind\",\"file\",\"reads\",\"verify\","    \
    "\"run\",\"ui\"],"                                                         \
    "\"properties\":{"                                                         \
    "\"description\":{\"type\":\"string\"},"                                   \
    "\"kind\":{\"type\":\"string\",\"enum\":[\"file\",\"run\"]},"              \
    "\"file\":{\"type\":\"string\"},"                                          \
    "\"reads\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},"          \
    "\"verify\":{\"type\":\"string\"},"                                        \
    "\"run\":{\"type\":\"string\"},"                                           \
    "\"ui\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}"              \
    "}"                                                                        \
    "}"                                                                        \
    "}"                                                                        \
    "}"                                                                        \
    "}"                                                                        \
    "}"                                                                        \
    "}"                                                                        \
    "}"

#define AGEMIR_EDIT_OR_FULL_SCHEMA                                             \
    "{"                                                                        \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"mode\",\"edits\",\"content\"],"                           \
    "\"properties\":{"                                                         \
    "\"mode\":{\"type\":\"string\",\"enum\":[\"edits\",\"full\"]},"            \
    "\"edits\":{"                                                              \
    "\"type\":\"array\","                                                      \
    "\"items\":{"                                                              \
    "\"type\":\"object\","                                                     \
    "\"additionalProperties\":false,"                                          \
    "\"required\":[\"find\",\"replace\"],"                                     \
    "\"properties\":{"                                                         \
    "\"find\":{\"type\":\"string\"},"                                          \
    "\"replace\":{\"type\":\"string\"}"                                        \
    "}"                                                                        \
    "}"                                                                        \
    "},"                                                                       \
    "\"content\":{\"type\":\"string\"}"                                        \
    "}"                                                                        \
    "}"

#endif
