#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include "helpers.h"

void send_cmd(int sock, char *line)
{
    char cmd[32], topic[64];
    int nr = sscanf(line, "%s %s", cmd, topic);
    if (!strcmp(cmd, "exit") && nr == 1)
    {
        uint16_t payload = 1;
        uint16_t nlen = htons(payload);
        char buf[3];
        memcpy(buf, &nlen, 2);
        buf[2] = 0; // COMANDA EXIT
        int ret = send(sock, buf, 3, 0);
        DIE(ret < 0, "message not sent to server");
    }
    else if (!strcmp(cmd, "subscribe") && nr == 2)
    {
        uint16_t payload = 1 + strlen(topic) + 1;
        uint16_t nlen = htons(payload);
        char buf[3];
        memcpy(buf, &nlen, 2);
        buf[2] = 1; // COMANDA SUBSCRIBE
        int ret = send(sock, buf, 3, 0);
        DIE(ret < 0, "message not sent to server");
        ssize_t rc = send(sock, topic, strlen(topic) + 1, 0);
        DIE(rc != (ssize_t)(strlen(topic) + 1), "send topic");
        printf("Subscribed to topic %s\n", topic);
    }
    else if (!strcmp(cmd, "unsubscribe") && nr == 2)
    {
        uint16_t payload = 1 + strlen(topic) + 1;
        uint16_t nlen = htons(payload);
        char buf[3];
        memcpy(buf, &nlen, 2);
        buf[2] = 2; // COMANDA UNSUBSCRIBE
        int ret = send(sock, buf, 3, 0);
        DIE(ret < 0, "message not sent to server");
        ssize_t rc = send(sock, topic, strlen(topic) + 1, 0);
        DIE(rc != (ssize_t)(strlen(topic) + 1), "send topic");
        printf("Unsubscribed from topic %s\n", topic);
    }
    else
        printf("Unknown command.\n");
}

int main(int argc, char **argv)
{
    if (argc != 4)
    {
        printf("\n Usage: %s <ip> <port>\n", argv[0]);
        return 1;
    }

    uint16_t port = (uint16_t)atoi(argv[3]);
    setvbuf(stdout, NULL, _IONBF, BUFSIZ);

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    DIE(sock < 0, "socket");
    int one = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    struct sockaddr_in serv;
    memset(&serv, 0, sizeof(serv));
    serv.sin_family = AF_INET;
    serv.sin_port = htons(port);
    DIE(inet_pton(AF_INET, argv[2], &serv.sin_addr) != 1, "inet_pton");
    DIE(connect(sock, (void *)&serv, sizeof(serv)) < 0, "connect");

    char idbuf[11];
    strncpy(idbuf, argv[1], 10);
    DIE(send(sock, idbuf, 11, 0) != 11, "send id");

    fd_set rfds, master;
    FD_ZERO(&master);
    FD_SET(STDIN_FILENO, &master);
    FD_SET(sock, &master);
    int fdmax = sock;

    char line[256];
    while (1)
    {
        rfds = master;
        DIE(select(fdmax + 1, &rfds, NULL, NULL, NULL) < 0, "select");

        // stdin
        if (FD_ISSET(STDIN_FILENO, &rfds))
        {
            if (fgets(line, sizeof(line), stdin) == NULL)
                break;
            send_cmd(sock, line);
            if (!strncmp(line, "exit", 4))
                break;
        }

        // primesc mesaj de la server
        if (FD_ISSET(sock, &rfds))
        {
            uint16_t nlen;
            ssize_t r = recv(sock, &nlen, 2, MSG_WAITALL);
            if (r == 0)
                break;
            DIE(r != 2, "recv len");
            uint16_t len = ntohs(nlen);
            char *buf = malloc(len);
            DIE(recv(sock, buf, len, MSG_WAITALL) != len, "recv pay");
            uint8_t type = buf[0];
            if (type == 3)
            {
                text_msg *txt = (text_msg *)(buf + 1);
                printf("%s:%d - %s - %s - %s\n", txt->origin_ip, txt->origin_port,
                       txt->topic, txt->datatype, txt->text);
            }
            else if (type == 0)
            {
                free(buf);
                break;
            }
            free(buf);
        }
    }

    close(sock);
    return 0;
}
