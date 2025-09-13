#ifndef HELPERS_H_
#define HELPERS_H_

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define DIE(cond, msg)                                                \
    do                                                                \
    {                                                                 \
        if (cond)                                                     \
        {                                                             \
            fprintf(stderr, "(%s:%d) %s\n", __FILE__, __LINE__, msg); \
            perror("syscall");                                        \
            exit(EXIT_FAILURE);                                       \
        }                                                             \
    } while (0)

typedef struct
{
    char id[11];
    int sockfd;
    struct sockaddr_in addr; // ultima adres TCP
} client_info;

// mesaj de pe UDP
typedef struct udp_msg
{
    char topic[50];
    uint8_t data_type; // 0,1,2,3 cum scrie in cerinta
    char body[1501];   // payload
} udp_msg;

// mesaj text de pe TCP
typedef struct text_msg
{
    char origin_ip[16];
    uint16_t origin_port; // port UDP sursa
    char topic[51];       // topic original
    char datatype[16];    // INT, STRING...
    char text[1501];
} text_msg;

typedef struct
{
    char **topics;
    size_t count;
} topic_vector;

typedef struct
{
    client_info cl_info; // id, sock, addr
    topic_vector subs;   // abonari
    bool connected;
} client_t;

#endif
