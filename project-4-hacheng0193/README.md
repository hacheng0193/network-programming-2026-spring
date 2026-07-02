[![Review Assignment Due Date](https://classroom.github.com/assets/deadline-readme-button-22041afd0340ce965d47ae6ef1cefeee28c7c493a6346c4f15d667ab976d596c.svg)](https://classroom.github.com/a/TUqz6VF1)

## 架構
parent server
    |
    | async_accept 收到 client
    |
    | fork()
    |
    +-- child:
    |      close acceptor
    |      start SocksSession(client socket)
    |      處理 SOCKS4 request / CONNECT / BIND / relay
    |
    +-- parent:
           close client socket
           do_accept()
           繼續等下一個 client