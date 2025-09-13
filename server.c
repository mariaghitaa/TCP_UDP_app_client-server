#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "helpers.h"

static client_t *clients = NULL;
static size_t nocli = 0; // nr total de clienti gestionati de server

void add_subscription(client_t *c, char *topic)
{
    for (size_t i = 0; i < c->subs.count; i++)
        if (!strcmp(c->subs.topics[i], topic))
            return;
    c->subs.topics = realloc(c->subs.topics, (c->subs.count + 1) * sizeof(char *));
    DIE(c->subs.topics == NULL, "realloc failed");
    // realocam memorie pt lista de topicuri
    c->subs.topics[c->subs.count] = strdup(topic);
    DIE(c->subs.topics[c->subs.count] == NULL, "strdup failed");
    c->subs.count = c->subs.count + 1;
}

void remove_subscription(client_t *c, char *topic)
{
    for (size_t i = 0; i < c->subs.count; i++)
        if (!strcmp(c->subs.topics[i], topic))
        {
            free(c->subs.topics[i]);
            for (size_t j = i; j < c->subs.count - 1; j++)
                c->subs.topics[j] = c->subs.topics[j + 1];
            c->subs.count = c->subs.count - 1;
            c->subs.topics = realloc(c->subs.topics, c->subs.count * sizeof(char *));
            if (c->subs.count > 0)
                DIE(c->subs.topics == NULL, "realloc failed");
            return;
        }
}

// cauta client dupa id
client_t *find_client_by_id(char *id)
{
    for (size_t i = 0; i < nocli; i++)
        if (!strcmp(clients[i].cl_info.id, id))
            return &clients[i];
    return NULL;
}

// creeaza un client nou
client_t *create_new_client(char *id)
{
    clients = realloc(clients, (nocli + 1) * sizeof(client_t));
    DIE(clients == NULL, "realloc failed");
    client_t *c = &clients[nocli++];
    memset(c, 0, sizeof(*c));
    strncpy(c->cl_info.id, id, 10);
    c->cl_info.sockfd = -1;
    c->connected = false;
    return c;
}

// cauta client dupa id, daca nu exista il creeaza
client_t *get_or_create(char *id)
{
    client_t *c = find_client_by_id(id);
    if (c != NULL)
        return c;
    return create_new_client(id);
}

// formatul mesajului TCP
// [2 octeti lungime][1 octet tip][payload]
// lungimea include tipul si payload ul
void send_msg(int sock, uint8_t type, void *payload, uint16_t paylen)
{
    uint16_t len = htons(paylen + 1);
    uint8_t header[3];
    memcpy(header, &len, 2);
    header[2] = type;
    DIE(send(sock, header, 3, 0) != 3, "send header");
    if (paylen)
    {
        ssize_t r = send(sock, payload, paylen, 0);
        DIE(r != paylen, "send payload");
    }
}

// construim mesajul text din mesajul UDP primit
void build_text_from_udp(udp_msg *udp, struct sockaddr_in *src, text_msg *txt)
{
    // converteste adresa IP sursa in string
    // si o copiaza in campul origin_ip al mesajului text
    char ipbuf[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &src->sin_addr, ipbuf, sizeof(ipbuf));
    strncpy(txt->origin_ip, ipbuf, sizeof(txt->origin_ip) - 1);

    // converteste portul sursei din network byte order in host byte order
    txt->origin_port = ntohs(src->sin_port);
    strncpy(txt->topic, udp->topic, sizeof(txt->topic));

    // in functie de tip construeieste mesajul
    if (udp->data_type == 0) // INT
    {
        strcpy(txt->datatype, "INT");
        int32_t val = ntohl(*(uint32_t *)(udp->body + 1));
        if (udp->body[0])
            val = -val;
        snprintf(txt->text, sizeof(txt->text), "%d", val);
    }
    else if (udp->data_type == 1) // SHORT_REAL
    {
        strcpy(txt->datatype, "SHORT_REAL");
        uint16_t r = ntohs(*(uint16_t *)udp->body);
        float val = (float)r / 100;
        snprintf(txt->text, sizeof(txt->text), "%.2f", val);
    }
    else if (udp->data_type == 2) // FLOAT
    {
        strcpy(txt->datatype, "FLOAT");
        int32_t n = ntohl(*(uint32_t *)(udp->body + 1));
        int pow = udp->body[5];
        double d = n;
        if (udp->body[0])
            d = -d;
        while (pow)
        {
            d /= 10;
            pow = pow - 1;
        }
        snprintf(txt->text, sizeof(txt->text), "%.*f", udp->body[5], d);
    }
    else if (udp->data_type == 3)
    {
        strcpy(txt->datatype, "STRING");
        strncpy(txt->text, udp->body, sizeof(txt->text) - 1);
    }
}

int wildcard(char *sub, char *topic)
{
    while (*topic != '\0' && *sub != '\0')
    {
        if (*sub == '+')
        {
            while (*topic != '/' && *topic != '\0')
                topic++;
            sub++;
        }
        if (*sub == '*')
            return 1;
        if (*sub != *topic)
            return 0;
        else
        {
            sub++;
            topic++;
        }
    }
    if (*sub == '\0' && *topic == '\0')
        return 1;
    return 0;
}

// trimit mesaj clientilor conectati in functie de topic
void send_msg_to_connected_clients(text_msg *txt)
{
    for (size_t i = 0; i < nocli; i++)
        if (clients[i].connected)
            for (size_t k = 0; k < clients[i].subs.count; k++)
                if (wildcard(clients[i].subs.topics[k], txt->topic))
                {
                    send_msg(clients[i].cl_info.sockfd, 3, txt, sizeof(*txt));
                    break;
                }
}

int main(int argc, char **argv)
{
    if (argc != 2)
    {
        printf("Usage: ./server <port>\n");
        return 0;
    }

    uint16_t port = (uint16_t)atoi(argv[1]);
    setvbuf(stdout, NULL, _IONBF, BUFSIZ);

    // sockets
    int udp = socket(AF_INET, SOCK_DGRAM, 0);
    int tcp = socket(AF_INET, SOCK_STREAM, 0);
    DIE(udp < 0 || tcp < 0, "socket");

    int good = 1;
    // UDP_REUSEADDR permite reutilizarea adresei
    setsockopt(tcp, SOL_SOCKET, SO_REUSEADDR, &good, sizeof(good));
    // TCP_NODELAY dezactiveaza Nagle
    setsockopt(tcp, IPPROTO_TCP, TCP_NODELAY, &good, sizeof(good));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;

    DIE(bind(udp, (void *)&addr, sizeof(addr)) < 0, "bind udp");
    DIE(bind(tcp, (void *)&addr, sizeof(addr)) < 0, "bind tcp");
    DIE(listen(tcp, 32) < 0, "listen");

    fd_set rfds, master;
    FD_ZERO(&master);
    FD_SET(STDIN_FILENO, &master);
    FD_SET(udp, &master);
    FD_SET(tcp, &master);
    int fdmax = tcp;

    while (1)
    {
        rfds = master;
        DIE(select(fdmax + 1, &rfds, NULL, NULL, NULL) < 0, "select");

        if (FD_ISSET(STDIN_FILENO, &rfds))
        {
            char buf[16];
            fgets(buf, sizeof(buf), stdin);
            if (!strncmp(buf, "exit", 4))
            {
                for (size_t i = 0; i < nocli; i++)
                    if (clients[i].connected)
                        send_msg(clients[i].cl_info.sockfd, 0, NULL, 0);
                break;
            }
        }

        // primesc mesaj de la clientii udp
        if (FD_ISSET(udp, &rfds))
        {
            udp_msg udpmsg;
            struct sockaddr_in src;
            socklen_t slen = sizeof(src);
            ssize_t r = recvfrom(udp, &udpmsg, sizeof(udpmsg), 0, (void *)&src, &slen);
            if (r <= 0)
                continue;
            text_msg txt;
            memset(&txt, 0, sizeof(txt));
            build_text_from_udp(&udpmsg, &src, &txt);
            send_msg_to_connected_clients(&txt);
        }

        // primesc mesaj de conectare pe socket ul tcp
        if (FD_ISSET(tcp, &rfds))
        {
            struct sockaddr_in cliaddr;
            socklen_t clen = sizeof(cliaddr);
            int newsock = accept(tcp, (void *)&cliaddr, &clen);
            DIE(newsock < 0, "accept");
            setsockopt(newsock, IPPROTO_TCP, TCP_NODELAY, &good, sizeof(good));
            char idbuf[11];
            ssize_t rc = recv(newsock, idbuf, 11, MSG_WAITALL);
            if (rc <= 0)
            {
                close(newsock);
                continue;
            }
            client_t *c = get_or_create(idbuf);
            if (c->connected) // duplicat
            {
                printf("Client %s already connected.\n", idbuf);
                send_msg(newsock, 0, NULL, 0);
                close(newsock);
            }
            else
            {
                // client nou
                c->cl_info.sockfd = newsock;
                c->cl_info.addr = cliaddr;
                c->connected = true;
                FD_SET(newsock, &master);
                if (newsock > fdmax)
                    fdmax = newsock;
                printf("New client %s connected from %s:%d.\n", idbuf, inet_ntoa(cliaddr.sin_addr), ntohs(cliaddr.sin_port));
            }
        }

        // iteram prin socketii TCP si verificam daca au date
        // de citit sau daca clientul s a deconectat
        for (int s = 0; s <= fdmax; ++s)
        {
            if (s == STDIN_FILENO || s == udp || s == tcp)
                continue;
            if (!FD_ISSET(s, &rfds))
                continue;

            // socketul s este un socket TCP
            client_t *thegoodclient = NULL;
            for (size_t i = 0; i < nocli; i++)
                if (clients[i].connected == true && clients[i].cl_info.sockfd == s)
                {
                    thegoodclient = &clients[i];
                    break;
                }
            if (!thegoodclient)
            {
                close(s);
                FD_CLR(s, &master);
                continue;
            }

            uint16_t len_net;
            ssize_t r = recv(s, &len_net, 2, MSG_WAITALL);
            if (r == 0)
            {
                printf("Client %s disconnected.\n", thegoodclient->cl_info.id);
                thegoodclient->connected = false;
                close(s);
                FD_CLR(s, &master);
                continue;
            }
            DIE(r != 2, "recv len");

            uint16_t len = ntohs(len_net);
            uint8_t *buf = malloc(len);
            DIE(recv(s, buf, len, MSG_WAITALL) != len, "recv payload");

            uint8_t cmd = buf[0];
            char *data = (char *)(buf + 1);

            if (cmd == 0)
            {
                thegoodclient->connected = false;
                close(s);
                FD_CLR(s, &master);
                printf("Client %s disconnected.\n", thegoodclient->cl_info.id);
            }
            else if (cmd == 1)
                add_subscription(thegoodclient, data);
            else if (cmd == 2)
                remove_subscription(thegoodclient, data);
            free(buf);
        }
    }

    // inchidem toate conexiunile active
    for (size_t i = 0; i < nocli; i++)
        if (clients[i].connected)
            close(clients[i].cl_info.sockfd);
    close(udp);
    close(tcp);
    return 0;
}
