#include <bits/stdc++.h>
#include <unistd.h>        // fork, exec, dup2, close
#include <sys/types.h>
#include <sys/wait.h>      // waitpid

#include <sys/socket.h>    // socket, bind, listen, accept
#include <netinet/in.h>    // sockaddr_in
#include <arpa/inet.h>     // htons, inet_addr

#include <cstdlib>         // exit, atoi, getenv, setenv
#include <fcntl.h>         // open (for redirection)
#include <signal.h> 
#include <errno.h>

using namespace std;   

struct Cmd {
    vector<string> argv;
    bool ordinary_pipe = false;   // |
    bool number_pipe = false;     // |N or !N
    int number_to = 0;
    bool pipe_stderr = false;     // !N
    bool redirect = false;        // >
    bool user_pipe_out = false;
    string filename;
};
struct UserPipe {
    bool exist = false;
    int pipe_fd[2]; // fd[0] read, fd[1] write
};

UserPipe user_pipes[31][31]; // [from][to]

struct numberpipe{ // solve number pipe
    int target_line;
    int pipe_fd[2]; // [0] read, [1] write
    bool pipe_stderr;
    bool write_end_open_in_parent;
};
struct Session { // session to store all state for the client terminal
    int current_line_idx=1;
    vector<numberpipe> number_pipes;
    map<string, string> env;
};
struct Client {
    int id=-1;                  // 1~30, 最小可用
    int fd=-1;                  // socket fd
    string name="";             // default ""
    string ip_port="";          // "140.113.215.62:1201"
    string buffer="";     // 處理 partial read
    bool active=false;
    Session session;
};


Client clients_list[31];
unordered_map<int, int> fd_to_id;  // fd -> user id
fd_set afds, rfds;
int maxfd;

int create_server(int port);
int allocate_user_id();
void init_client_slot(int id, int fd, const string& ip, int port);
void send_str(int fd, const string& s);
void broadcast(const string& msg);
void welcome(int fd);
void prompt(int fd);
void login_broadcast(int id);
void logout_broadcast(int id);
void accept_new_client(int listenfd);
void remove_client(int id);

int builtin_commands(vector<string>& v, Client& cli);
int exec_cmd(string arg);
numberpipe* find_numberpipe(vector<numberpipe>& number_pipes, int target_line);
int find_ready_numberpipe(vector<numberpipe>& number_pipes, int current_line);
void parse_lines(vector<vector<Cmd>>& lines, string s);
void shell(Client& cli, string s);

void handle_line(Client& cli, const string& line);
void handle_client_readable(int fd);
void sigchld_handler(int signo);

int main(int argc, char* argv[]){
    if (argc != 2) {
        cerr << "Usage: " << argv[0] << " <port>" << endl;
        exit(1);
    }
    int port = atoi(argv[1]);
    int listenfd = create_server(port);

    FD_ZERO(&afds);
    FD_SET(listenfd, &afds);
    maxfd = listenfd;

    while (true) {
        rfds = afds;
        int nready = select(maxfd + 1, &rfds, NULL, NULL, NULL);
        if (nready < 0) {
            // handle EINTR or other error
            continue;
        }

        if (FD_ISSET(listenfd, &rfds)) { // accept
            accept_new_client(listenfd);
        }

        for (int fd = 0; fd <= maxfd; ++fd) {
            if (fd == listenfd) continue;
            if (FD_ISSET(fd, &rfds)) {
                handle_client_readable(fd);
            }
        }
    }

    return 0;
}
int create_server(int port){
    // child zombie handler
    struct sigaction sa;
    sa.sa_handler = sigchld_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGCHLD, &sa, NULL);

    int listenfd = socket(AF_INET, SOCK_STREAM, 0);

    // SO_REUSEADDR
    int yes = 1;
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    // bind socket
    sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_addr.s_addr = INADDR_ANY;
    serv_addr.sin_port = htons(port);

    bind(listenfd, (sockaddr*)&serv_addr, sizeof(serv_addr));

    // listen
    listen(listenfd, 30);

    cout<<"Server is listening on port " << port << "..." << endl;

    return listenfd;
}
int allocate_user_id(){
    for(int i=1;i<=30;i++){
        if(!clients_list[i].active) return i;
    }
    return -1;
}
void send_str(int fd, const string& s){
    write(fd, s.c_str(), s.size());
}
void broadcast(const string& msg){
    for(int i=1;i<=30;i++){
        if(clients_list[i].active){
            send_str(clients_list[i].fd, msg);
        }
    }
}
void init_client_slot(int id, int fd, const string& ip, int port){
    cout << "Client: " << ip << ":" << port << endl;
    clients_list[id].id = id;
    clients_list[id].fd = fd;
    clients_list[id].name = "(no name)";
    clients_list[id].ip_port = string(ip) + ":" + to_string(port);
    clients_list[id].buffer = "";
    clients_list[id].active = true;
    clients_list[id].session = Session();
    clients_list[id].session.env["PATH"] = "bin:.";
}

void welcome(int fd){
    string welcome_msg =
        "****************************************\n"
        "** Welcome to the information server. **\n"
        "****************************************\n";
    send_str(fd, welcome_msg);
}
void prompt(int fd){
    send_str(fd, "% ");
}
void login_broadcast(int id){
    string login =
        "*** User '"+ clients_list[id].name + "' entered from " +
        clients_list[id].ip_port + ". ***\n";
    broadcast(login);
}
void logout_broadcast(int id){
    string logout =
        "*** User '"+ clients_list[id].name + "' left. ***\n";
    broadcast(logout);
}
void accept_new_client(int listenfd){
    // accept client
    sockaddr_in cli_addr;
    socklen_t cli_len = sizeof(cli_addr);

    int connfd = accept(listenfd, (sockaddr*)&cli_addr, &cli_len);
    if (connfd < 0) return;

    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &(cli_addr.sin_addr), ip, INET_ADDRSTRLEN);

    int port = ntohs(cli_addr.sin_port);
    int id = allocate_user_id();
    
    init_client_slot(id, connfd, ip, port);

    // add to fd set
    FD_SET(connfd, &afds);
    maxfd = max(maxfd, connfd);
    fd_to_id[connfd] = id;

    // welcome/login message
    welcome(connfd);
    login_broadcast(id);
    prompt(connfd);
}
void clear_user_pipes_of(int id) {
    for (int i = 1; i <= 30; i++) {
        if (user_pipes[id][i].exist) {
            close(user_pipes[id][i].pipe_fd[0]);
            close(user_pipes[id][i].pipe_fd[1]);
            user_pipes[id][i].exist = false;
        }

        if (user_pipes[i][id].exist) {
            close(user_pipes[i][id].pipe_fd[0]);
            close(user_pipes[i][id].pipe_fd[1]);
            user_pipes[i][id].exist = false;
        }
    }
}
void remove_client(int id){
    int fd = clients_list[id].fd;
    FD_CLR(fd, &afds);
    close(fd);
    fd_to_id.erase(fd);
    clear_user_pipes_of(id);

    clients_list[id] = Client(); // reset
    clients_list[id].id = id;

    if (fd == maxfd) {
        while (maxfd >= 0 && !FD_ISSET(maxfd, &afds)) {
            --maxfd;
        }
    }
}
int builtin_commands(vector<string>& v, Client& cli){ // -1: exit, 1: continue, 0: nothing happen
    // Built-in command "exit", "setenv", "printenv"
    if(v[0]=="exit") {
        return -1;
    }
    // setenv [var] [value]
    else if(v[0]=="setenv"){
        // printf("Set environment variable: %s=%s\n", var.c_str(), value.c_str());
        cli.session.env[v[1]] = v[2];
        return 1;
    }
    // printenv [var]
    else if(v[0]=="printenv"){
        if (cli.session.env.count(v[1])) {
            string msg = cli.session.env[v[1]] + "\n";
            send_str(cli.fd, msg);
        }
        return 1;
    }
    else if(v[0]=="who"){
        string msg = "<ID>\t<fd>\t<nickname>\t<IP:port>\t<indicate me>\n"; 

        for(int i=1;i<=30;i++){
            Client c = clients_list[i];
            if(c.active){
                msg+=to_string(c.id)+"\t"+to_string(c.fd)+"\t"+c.name+"\t"+c.ip_port;
                if(c.id==cli.id){
                    msg+="\t<-me";
                }
                msg+="\n";
            }
            
        }
        send_str(cli.fd, msg);
        return 1;
    }
    // name <new name>:
    else if(v[0]=="name"){ 
        string msg;
        for(int i=1;i<=30;i++){
            Client c = clients_list[i];
            if(c.active && c.name==v[1]){
                msg = "*** User '"+v[1]+"' already exists. ***\n";
                send_str(cli.fd, msg);
                return 1;
            }
            
        }
        cli.name = v[1];
        msg="*** User from " + cli.ip_port + " is named '" + v[1] + "'. ***\n";
        broadcast(msg);
        return 1;
    }
    // tell <user id> <message>
    else if(v[0]=="tell"){
        int target_id = stoi(v[1]);
        string msg="";
        if(target_id < 1 || target_id > 30 || clients_list[target_id].active){
            string message = v[2];
            for(int i=3;i<v.size();i++) {
                message+=' ';
                message+=v[i];
            }
            string msg = "*** "+cli.name+" told you ***: "+message+"\n";
            send_str(clients_list[target_id].fd, msg);
        }
        else{
            msg = "*** Error: user #"+v[1]+" does not exist yet. ***\n";
            send_str(cli.fd, msg);
        }
        return 1;
    }
    // yell <message>
    else if(v[0]=="yell"){
        string message = v[1];
        for(int i=2;i<v.size();i++) {
            message+=' ';
            message+=v[i];
        }
        string msg = "*** "+cli.name+" yelled ***: "+message+"\n";
        broadcast(msg);
        return 1;
    }
    else return 0;
}
int exec_cmd(string arg){
    vector<char*> v;
    v.push_back(strdup(arg.c_str()));
    v.push_back(NULL);
    return execvp(v[0], &v[0]);
}
numberpipe* find_numberpipe(vector<numberpipe>& number_pipes, int target_line){
    for(auto& np : number_pipes){
        if(np.target_line == target_line){
            return &np;
        }
    }
    return nullptr;
}
int find_ready_numberpipe(vector<numberpipe>& number_pipes, int current_line){
    for(int i = 0; i < (int)number_pipes.size(); i++){
        if(number_pipes[i].target_line == current_line){
            return i;
        }
    }
    return -1;
}
void parse_lines(vector<vector<Cmd>>& lines, string s, int& user_pipe_in, int& user_pipe_out){
    vector<Cmd> line;
    string token="", cmd="", arg="", var="", value="";
    stringstream ss;
    ss.str(""); // Clear the stringstream
    ss.clear(); // Clear any error flags
    ss<<s;
    // parse cmd lines
    Cmd cur_cmds;
    while(ss>>token){
        if(token=="|"){// | 
            cur_cmds.ordinary_pipe = true;
            line.push_back(cur_cmds);
            cur_cmds = Cmd();
        }
        else if (token.size()>=2 && (token[0] == '|' || token[0] == '!') && isdigit(token[1])) { // |2, |!2
            cur_cmds.number_pipe = true;
            cur_cmds.number_to = stoi(token.substr(1)); // get the number after | or !
            cur_cmds.pipe_stderr = (token[0] == '!');
            line.push_back(cur_cmds);
            cur_cmds = Cmd();
            lines.push_back(line);
            line.clear();
        }
        else if(token==">"){
            cur_cmds.redirect = true;
            cur_cmds.argv.push_back(token);
        }
        // user pipe
        else if(token.size()>=2 && token[0]=='<' && isdigit(token[1])){
            user_pipe_in = stoi(token.substr(1));
        }
        else if(token.size()>=2 && token[0]=='>' && isdigit(token[1])){
            user_pipe_out = stoi(token.substr(1));
            cur_cmds.user_pipe_out = true;
            // line.push_back(cur_cmds);
            // cur_cmds = Cmd();
            // lines.push_back(line);
            // line.clear();
        }
        else cur_cmds.argv.push_back(token);
    }
    if(token[0]!='|' && token[0]!='!'){
        line.push_back(cur_cmds);
        lines.push_back(line);
    } 
}
bool check_user_pipe_in(int from, int to, string command){
    Client sender = clients_list[from];
    Client receiver = clients_list[to];
    if(from < 1 || from > 30 || !clients_list[from].active){
        string msg = "*** Error: user #" + to_string(from) +" does not exist yet. ***\n";
        send_str(receiver.fd, msg);
        return false;
    }
    else if(!user_pipes[from][to].exist){
        string msg = "*** Error: the pipe #" + to_string(from) +
             "->#" + to_string(to) +
             " does not exist yet. ***\n";
        send_str(receiver.fd, msg);
        return false;
    }
    else{
        string msg = "*** " + receiver.name + " (#" + to_string(receiver.id) + 
                ") just received from " + sender.name + " (#" + to_string(sender.id) + 
                ") by '" + command + "' ***\n";
        broadcast(msg);
        return true;
    }
}
bool check_user_pipe_out(int from, int to, string command){
    Client sender = clients_list[from];
    Client receiver = clients_list[to];
    if(to < 1 || to > 30 || !clients_list[to].active){
        string msg = "*** Error: user #" + to_string(to) +" does not exist yet. ***\n";
        send_str(sender.fd, msg);
        return false;
    }
    else if(user_pipes[from][to].exist){
        string msg = "*** Error: the pipe #" + to_string(from) +
             "->#" + to_string(to) +
             " already exists. ***\n";
        send_str(sender.fd, msg);
        return false;
    }
    else {
        string msg = "*** " + sender.name + " (#" + to_string(sender.id) +
             ") just piped '" + command + "' to " +
             receiver.name + " (#" + to_string(receiver.id) +
             ") ***\n";
        broadcast(msg);
        return true;
    }
}
void shell(Client& cli, string s){
    string arg;
    string cmd;
    vector<vector<Cmd>> lines;

    int flag;
    int user_pipe_in = -1;
    int user_pipe_out = -1;
    int user_pipe_in_fd=-1;
    int user_pipe_out_fd=-1;
    // set the environment variable PATH to bin/ and ./ initially.
    if(s!=""){
        cout<<cli.session.current_line_idx<<' '<<to_string(cli.id)<<' '<<s<<endl;
        parse_lines(lines, s, user_pipe_in, user_pipe_out);
        cout<<"User pipe in:"<<to_string(user_pipe_in)<<", out:"<<to_string(user_pipe_out)<<"\n";
        int default_in = STDIN_FILENO;
        int default_out = cli.fd;
        int default_err = cli.fd;
        for(auto cmds : lines){
            int n = cmds.size(); // how many cmds we need to pipe
            queue<pid_t> pids;
            int prev_read=-1;
            flag = 0;
            if(n == 1 && !cmds[0].argv.empty()){
                flag = builtin_commands(cmds[0].argv, cli);
                if(flag == -1) break;
                if(flag == 1){
                    cmds.clear();
                    cli.session.current_line_idx++;
                    continue;
                }
            }
            bool read_from_user_pipe = false;
            bool send_to_user_pipe = false;
            int from, to;
            if(user_pipe_in!=-1){
                cout<<"user_pipe_in!=-1\n";
                from = user_pipe_in;
                to = cli.id;
                read_from_user_pipe = check_user_pipe_in(from, to, s); // s is original full command
                if(read_from_user_pipe){
                    user_pipes[from][to].exist = false;
                    user_pipe_in_fd = user_pipes[from][to].pipe_fd[0];
                    default_in = user_pipe_in_fd;
                }
                else {
                    default_in = open("/dev/null", O_RDONLY);
                }
            }
            if(user_pipe_out!=-1){
                cout<<"user_pipe_out!=-1\n";
                from = cli.id;
                to = user_pipe_out;
                send_to_user_pipe = check_user_pipe_out(from, to, s); // s is original full command
                if(send_to_user_pipe){
                    user_pipes[from][to].exist = true;
                    if(pipe(user_pipes[from][to].pipe_fd) == -1){
                        perror("user pipe");
                        exit(1);
                    }
                    user_pipe_out_fd = user_pipes[from][to].pipe_fd[1];
                    default_out = user_pipe_out_fd;
                }
                else{
                    default_out = open("/dev/null", O_WRONLY);
                }
            }
            int ready_np_index = find_ready_numberpipe(cli.session.number_pipes, cli.session.current_line_idx);
            if(ready_np_index!=-1 && cli.session.number_pipes[ready_np_index].write_end_open_in_parent){
                close(cli.session.number_pipes[ready_np_index].pipe_fd[1]);
                cli.session.number_pipes[ready_np_index].write_end_open_in_parent = false;
            }
            for(int i=0;i<n;i++){ // we need to create n-1 pipes to connect n commands
                int pipefd[2];// 0:read, 1:write
                if(cmds[i].ordinary_pipe){
                    if(pipe(pipefd) == -1){
                        perror("pipe");
                        exit(1);
                    }
                }
                numberpipe* target_np = nullptr;
                if(cmds[i].number_pipe){
                    target_np = find_numberpipe(cli.session.number_pipes, cli.session.current_line_idx + cmds[i].number_to);
                    if(target_np==nullptr){
                        numberpipe new_np;
                        new_np.target_line = cli.session.current_line_idx + cmds[i].number_to;
                        new_np.pipe_stderr = cmds[i].pipe_stderr;
                        new_np.write_end_open_in_parent = true;
                        if(pipe(new_np.pipe_fd) == -1){
                            perror("number pipe");
                            exit(1);
                        }
                        cli.session.number_pipes.push_back(new_np);
                        target_np = &cli.session.number_pipes.back();
                    }
                    // fprintf(stderr, "I:%d, current_line:%d\n",i, current_line);
                }
                FORK:
                pid_t pid_i = fork();
                if(pid_i < 0){
                    // clean up zombie process
                    while(waitpid(-1,nullptr,WNOHANG) > 0){}
                    goto FORK;
                    // fprintf(stderr, "Fork Failed");
                    // exit(-1);
                }
                else if(pid_i==0){ // child process
                    // pipe setup
                    if(i==0 && default_in != STDIN_FILENO){ 
                        // from = user_pipe_in;
                        // to = cli.id;
                        cout<<"stdin <- user pipe read\n";
                        
                        if (dup2(default_in, STDIN_FILENO) == -1) {
                            perror("stdin <- user pipe read");
                            exit(1);
                        }
                        close(default_in);
                        // close(user_pipes[from][to].pipe_fd[1]);
                    }
                    else if(ready_np_index != -1 && i==0){
                        //fprintf(stderr, "number pipe ready: %d current line: %d \n",cli.session.number_pipes[ready_np_index].target_line, cli.session.current_line_idx);
                        if (dup2(cli.session.number_pipes[ready_np_index].pipe_fd[0], STDIN_FILENO) == -1) {
                            perror("stdin <- number pipe read");
                            exit(1);
                        }
                        close(cli.session.number_pipes[ready_np_index].pipe_fd[0]);
                        close(cli.session.number_pipes[ready_np_index].pipe_fd[1]);
                    }
                    else if(prev_read!=-1){
                        // child 2~n: stdin <- pipe read
                        if (dup2(prev_read, STDIN_FILENO) == -1) {
                            perror("stdin <- pipe read");
                            exit(1);
                        }
                        close(prev_read); // close prev_read in child process
                    }
                    if(i == n - 1 && default_out != cli.fd){
                        // from = cli.id;
                        // to = user_pipe_out;
                        cout<<"stdout -> user pipe write\n";
                        
                        if (dup2(default_out, STDOUT_FILENO) == -1) {
                            perror("stdout -> user pipe write");
                            exit(1);
                        }
                        close(default_out);
                        // close(user_pipes[from][to].pipe_fd[0]);   // child 不讀
                        // close(user_pipes[from][to].pipe_fd[1]);   // dup2 完就可以關原 fd
                        
                    }
                    else if(cmds[i].ordinary_pipe){
                        // child 1~n-1: stdout -> pipe write
                        if (dup2(pipefd[1], STDOUT_FILENO) == -1) {
                            perror("stdout -> pipe write");
                            exit(1);
                        }
                        close(pipefd[1]);
                        // stderr -> cli.fd
                        if (dup2(default_err, STDERR_FILENO) == -1) {
                            perror("stdout -> cli.fd");
                            exit(1);
                        }
                        close(default_err);
                    }
                    else if(cmds[i].number_pipe){
                        // fprintf(stderr, "number pipe write: %d current line: %d\n",target_np->target_line, current_line);
                        if (dup2(target_np->pipe_fd[1], STDOUT_FILENO) == -1) {
                            perror("stdout -> number pipe write");
                            exit(1);
                        }
                        if(target_np->pipe_stderr){
                            if (dup2(target_np->pipe_fd[1], STDERR_FILENO) == -1) {
                                perror("stderr -> number pipe write");
                                exit(1);
                            }
                        }
                        close(target_np->pipe_fd[0]);   // child 不讀
                        close(target_np->pipe_fd[1]);   // dup2 完就可以關原 fd
                    }
                    else{
                        // normal output, err
                        if (dup2(default_out, STDOUT_FILENO) == -1) {
                            perror("dup2 stdout");
                            exit(1);
                        }
                        if (dup2(default_err, STDERR_FILENO) == -1) {
                            perror("dup2 stderr");
                            exit(1);
                        }
                        close(default_out);
                        close(default_err);
                    }
                    vector<char*> v;
                    cmd = cmds[i].argv[0];
                    v.push_back(strdup(cmd.c_str()));
                    int fd;
                    string direction;
                    int k=1;
                    int len = cmds[i].argv.size();
                    while(k<len){
                        arg = cmds[i].argv[k];
                        if(arg==cmd) {
                            k++;
                            continue;
                        }
                        else if(arg==">"){
                            k++;
                            direction = cmds[i].argv[k];
                            // create output file
                            fd = creat(direction.c_str(), 0644);
                            if (fd == -1) {
                                perror("creat");
                                exit(1);
                            }
                            if (dup2(fd, STDOUT_FILENO) == -1) {
                                perror("dup2");
                                exit(1);
                            }
                            close(fd);
                            break;
                        }
                        v.push_back(strdup(arg.c_str()));
                        k++;
                    }
                    v.push_back(NULL);
                    if(cmds[i].ordinary_pipe){
                        close(pipefd[0]);
                        close(pipefd[1]);
                    }
                    // 套用該 client 的 env
                    for (auto &kv : cli.session.env) {
                        setenv(kv.first.c_str(), kv.second.c_str(), 1);
                    }
                    if(execvp(v[0], &v[0])==-1){ // unknown command handling
                        fprintf(stderr, "Unknown command: [%s].\n", v[0]);
                        exit(0);
                    }
                }

                // parent process 
                if(prev_read!=-1){
                    close(prev_read); // close prev_read in parent
                    prev_read = -1;
                }
                // parent closes write end of new pipe, keeps read end for next cmd
                if(cmds[i].ordinary_pipe){
                    close(pipefd[1]);
                    prev_read = pipefd[0];
                }
                // only wait for non-number pipe child
                if(!cmds[i].number_pipe){
                    pids.push(pid_i);
                }
            }
            if(!cmds[n-1].number_pipe){
                while(!pids.empty()){
                    waitpid(pids.front(), nullptr, 0);
                    pids.pop();
                }
            }
            else{
                while (waitpid(-1, nullptr, WNOHANG) > 0) {}
            }
            if(ready_np_index != -1){
                close(cli.session.number_pipes[ready_np_index].pipe_fd[0]);
                cli.session.number_pipes.erase(cli.session.number_pipes.begin() + ready_np_index);
            }
            if(flag==-1) return;
            cli.session.current_line_idx++;
        }
        if(user_pipe_in_fd!=-1){
            close(user_pipe_in_fd);
        }
        if (user_pipe_out_fd != -1) {
            close(user_pipe_out_fd);
        }
        if(flag==-1) return;
    }
}
void handle_line(Client& cli, const string& line) {
    
    if (line == "exit") {
        logout_broadcast(cli.id);
        remove_client(cli.id);
        return;
    }
    shell(cli, line);
    // 其他先不做
    prompt(cli.fd);
}
void handle_client_readable(int fd){
    char buf[4096];
    int n = read(fd, buf, sizeof(buf));

    int id = fd_to_id[fd];

    if(n<=0){ // disconnect
        remove_client(id);
        logout_broadcast(id);
        return;
    }

    clients_list[id].buffer.append(buf, n);

    size_t pos;
    while ((pos = clients_list[id].buffer.find('\n')) != string::npos) {
        string line = clients_list[id].buffer.substr(0, pos);
        clients_list[id].buffer.erase(0, pos + 1);

        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        // handle one line
        handle_line(clients_list[id], line);
    }
}
void sigchld_handler(int signo){
    int saved_errno = errno;
    while (waitpid(-1, nullptr, WNOHANG) > 0) {}
    errno = saved_errno;
}
