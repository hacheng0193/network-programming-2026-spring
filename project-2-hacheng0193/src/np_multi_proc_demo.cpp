#include <iostream>
#include <string>
#include <cstring>
#include <vector>
#include <queue>
#include <sstream>

#include <unistd.h>        // fork, exec, dup2, close
#include <sys/types.h>
#include <sys/wait.h>      // waitpid

#include <sys/socket.h>    // socket, bind, listen, accept
#include <netinet/in.h>    // sockaddr_in
#include <arpa/inet.h>     // htons, inet_addr

#include <cstdlib>         // exit, atoi, getenv, setenv
#include <fcntl.h>         // open (for redirection)
#include <signal.h>        // signal (optional, SIGCHLD)
#include <bits/stdc++.h>  

#include <sys/ipc.h>
#include <sys/shm.h>

#include <sys/stat.h>   // mkfifo
#include <fcntl.h>      // open
#include <unistd.h>     // unlink, close
#include <dirent.h>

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

struct ShmClient {
    int id;
    int fd;
    int pid;
    bool active;
    char name[50];
    char ip_port[50];
    char group_name[50];
};
struct UserPipe {
    bool exist = false;
};
struct SharedMemory {
    ShmClient clients[31];
    char msg[4096];
    UserPipe user_pipes[31][31]; // [from][to]
};

struct numberpipe{ // solve number pipe
    int target_line;
    int pipe_fd[2]; // [0] read, [1] write
    bool pipe_stderr;
    bool write_end_open_in_parent;
};


struct Session { // session to store all state for the client terminal
    int id;
    int fd;
    int current_line_idx=1;
    vector<numberpipe> number_pipes;
    map<string, string> env;
};
int shmid=-1;
SharedMemory* shm = nullptr;

void init_shm_memory();

int create_server(int port);
int allocate_user_id();
void send_str(int fd, const string& s);
void broadcast(const string& msg);
void welcome();
void prompt(int fd);
void login_broadcast(int id);
void logout_broadcast(int id);
void accept_new_client(int listenfd);
// void remove_client(int id);

int builtin_commands(vector<string>& v, Session& session);
/*
int exec_cmd(string arg);
numberpipe* find_numberpipe(vector<numberpipe>& number_pipes, int target_line);
int find_ready_numberpipe(vector<numberpipe>& number_pipes, int current_line);
*/
void parse_lines(vector<vector<Cmd>>& lines, string s);

void shell(Session& session, int fd, string s);

void handle_line(ShmClient& cli, const string& line);
void handle_client_readable(int fd, int id);
void handle_client(int fd, int id);

void handler(int signo); // for broadcast
void sigchld_handler(int signo);
void clean_user_pipe_dir() {
    mkdir("user_pipe", 0777);

    DIR* dir = opendir("user_pipe");
    if (!dir) return;

    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        string name = entry->d_name;

        if (name == "." || name == "..") continue;

        string path = "user_pipe/" + name;
        unlink(path.c_str());
    }

    closedir(dir);
}
void cleanup_shared_memory() {
    // clear shared memory
    if (shm != (void*)-1 && shm != nullptr) {
        shmdt(shm);              // detach
        shm = nullptr;
    }
    if (shmid >= 0) {
        shmctl(shmid, IPC_RMID, nullptr);  // remove
        shmid = -1;
    }
    clean_user_pipe_dir();
}

void sigint_handler(int signo) {
    cleanup_shared_memory();
    exit(0);
}
int main(int argc, char* argv[]){
    if (argc != 2) {
        cerr << "Usage: " << argv[0] << " <port>" << endl;
        exit(1);
    }
    int port = atoi(argv[1]);
    init_shm_memory();
    signal(SIGINT, sigint_handler);
    
    clean_user_pipe_dir();
    int listenfd = create_server(port);

    while (true) {
        accept_new_client(listenfd);
    }
    cleanup_shared_memory();
    return 0;
}
void init_shm_memory(){
    // init shared memory
    shmid = shmget(IPC_PRIVATE, sizeof(SharedMemory), IPC_CREAT | 0600);
    if (shmid < 0) {
        perror("shmget");
        exit(1);
    }

    shm = (SharedMemory*) shmat(shmid, NULL, 0);
    if (shm == (void*) -1) {
        perror("shmat");
        exit(1);
    }
    for (int i = 1; i <= 30; i++) {
        shm->clients[i].id = i;
        shm->clients[i].fd = -1;
        shm->clients[i].pid = -1;
        shm->clients[i].active = false;
        strcpy(shm->clients[i].name, "(no name)");
        strcpy(shm->clients[i].ip_port, "");
        for (int j = 1; j <= 30; j++) {
            shm->user_pipes[i][j].exist = false;
        }
    }
    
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
int allocate_user_id() {
    for (int i = 1; i <= 30; i++) {
        if (!shm->clients[i].active) return i;
    }
    return -1;
}
void send_str(int fd, const string& s){
    write(fd, s.c_str(), s.size());
}
void broadcast(const string& msg){
    strcpy(shm->msg, msg.c_str());

    for(int i = 1; i <= 30; i++){
        if(shm->clients[i].active){
            kill(shm->clients[i].pid, SIGUSR1);
        }
    }
}
void welcome(){
    string welcome_msg =
        "****************************************\n"
        "** Welcome to the information server. **\n"
        "****************************************\n";
    send_str(STDOUT_FILENO, welcome_msg);
}
void prompt(int fd){
    send_str(fd, "% ");
}
void login_broadcast(int id){
    string login =
        "*** User '"+ string(shm->clients[id].name) + "' entered from " +
        string(shm->clients[id].ip_port) + ". ***\n";
    broadcast(login);
}
void logout_broadcast(int id){
    string logout =
        "*** User '"+ string(shm->clients[id].name) + "' left. ***\n";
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
    pid_t pid = fork();

    if (pid == 0) {
        // child
        close(listenfd);

        signal(SIGUSR1, handler);

        shm->clients[id].id = id;
        shm->clients[id].fd = connfd;
        shm->clients[id].pid = getpid();
        shm->clients[id].active = true;
        strcpy(shm->clients[id].name, "(no name)");
        snprintf(shm->clients[id].ip_port, sizeof(shm->clients[id].ip_port),
                 "%s:%d", ip, port);
        strcpy(shm->clients[id].group_name, "");
        dup2(connfd, STDIN_FILENO);
        dup2(connfd, STDOUT_FILENO);
        dup2(connfd, STDERR_FILENO);

        // welcome/login message
        welcome();
        login_broadcast(id);
        // prompt(connfd);
        handle_client(connfd, id);
        close(connfd);
        //handle_client(connfd, id);
        exit(0);
    } 
    else {
        // parent
        shm->clients[id].id = id;
        shm->clients[id].fd = connfd;
        shm->clients[id].pid = pid;
        shm->clients[id].active = true;
        strcpy(shm->clients[id].name, "(no name)");
        snprintf(shm->clients[id].ip_port, sizeof(shm->clients[id].ip_port),
                 "%s:%d", ip, port);
        strcpy(shm->clients[id].group_name, "");
        close(connfd);
    }
    // welcome/login message
    // welcome(connfd);
    // login_broadcast(id);
    // prompt(connfd);
}
string fifo_path(int from, int to) {
    return "user_pipe/" + to_string(from) + "_" + to_string(to);
}
void clear_user_pipes_of(int id) {
    for (int i = 1; i <= 30; i++) {
        string p1 = fifo_path(id, i);
        string p2 = fifo_path(i, id);
        if (shm->user_pipes[id][i].exist) {
            shm->user_pipes[id][i].exist = false;
            unlink(p1.c_str());
        }

        if (shm->user_pipes[i][id].exist) {
            
            shm->user_pipes[i][id].exist = false;
            unlink(p2.c_str());
        }
    }
}
void remove_client(int id){
    // close(shm->clients[id].fd);
    shm->clients[id].active = 0;
    shm->clients[id].fd = 0;
    shm->clients[id].pid = 0;
    shm->clients[id].name[0] = '\0';
    shm->clients[id].ip_port[0] = '\0';
    shm->clients[id].group_name[0] = '\0';
    clear_user_pipes_of(id);
}

int builtin_commands(vector<string>& v, Session& session){ // -1: exit, 1: continue, 0: nothing happen
    // Built-in command "exit", "setenv", "printenv"
    int clientid = session.id;
    int clientfd = session.fd;
    if(v[0]=="exit") {
        return -1;
    }
    // setenv [var] [value]
    else if(v[0]=="setenv"){
        // printf("Set environment variable: %s=%s\n", var.c_str(), value.c_str());
        session.env[v[1]] = v[2];
        return 1;
    }
    // printenv [var]
    else if(v[0]=="printenv"){
        if (session.env.count(v[1])) {
            string msg = session.env[v[1]] + "\n";
            send_str(clientfd, msg);
        }
        return 1;
    }
    else if(v[0]=="who"){
        string msg = "<ID>\t<fd>\t<nickname>\t<IP:port>\t<indicate me>\n"; 

        for(int i=1;i<=30;i++){
            if(shm->clients[i].active){
                msg+=to_string(shm->clients[i].id)+"\t"+to_string(shm->clients[i].fd)+"\t"+string(shm->clients[i].name)+"\t"+string(shm->clients[i].ip_port);
                if(shm->clients[i].id==clientid){
                    msg+="\t<-me";
                }
                msg+="\n";
            }
            
        }
        send_str(clientfd, msg);
        return 1;
    }
    // name <new name>:
    else if(v[0]=="name"){ 
        string msg;
        for(int i=1;i<=30;i++){
            if(shm->clients[i].active && shm->clients[i].name==v[1]){
                msg = "*** User '"+v[1]+"' already exists. ***\n";
                send_str(clientfd, msg);
                return 1;
            }
            
        }
        strcpy(shm->clients[clientid].name, v[1].c_str());
        msg="*** User from " + string(shm->clients[clientid].ip_port) + " is named '" + v[1] + "'. ***\n";
        broadcast(msg);
        return 1;
    }
    // tell <user id> <message>
    else if(v[0]=="tell"){
        int target_id = stoi(v[1]);
        string msg="";
        if(target_id < 1 || target_id > 30 || shm->clients[target_id].active){
            string message = v[2];
            for(int i=3;i<v.size();i++) {
                message+=' ';
                message+=v[i];
            }
            string msg = "*** "+string(shm->clients[clientid].name)+" told you ***: "+message+"\n";
            strcpy(shm->msg, msg.c_str());
            kill(shm->clients[target_id].pid, SIGUSR1);
        }
        else{
            msg = "*** Error: user #"+v[1]+" does not exist yet. ***\n";
            send_str(shm->clients[clientid].fd, msg);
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
        string msg = "*** "+string(shm->clients[clientid].name)+" yelled ***: "+message+"\n";
        broadcast(msg);
        return 1;
    }
    
    // group <group_name> <user_id>
    else if(v[0] == "group"){
        string group_name = v[1];

        for(int i = 2; i < v.size(); i++){
            int uid = stoi(v[i]);

            if(uid < 1 || uid > 30 || !shm->clients[uid].active){
                continue;
            }

            strcpy(shm->clients[uid].group_name, group_name.c_str());
        }

        return 1;
    }
    // grouptell <group_name> <message>
    else if(v[0] == "grouptell"){
        string group_name = v[1];

        string msg;
        for(int i = 2; i < v.size(); i++){
            if(i > 2) msg += " ";
            msg += v[i];
        }

        if(shm->clients[clientid].group_name!=group_name){
            string err = "*** Error: user #" + to_string(clientid) +
                        " not in " + group_name + ". ***\n";
            send_str(shm->clients[clientid].fd, err);
            return 1;
        }

        string full_msg = "*** " + string(shm->clients[clientid].name) +
                        " told group " + group_name + " ***: " + msg + "\n";

        strcpy(shm->msg, full_msg.c_str());

        for(int i = 1; i <= 30; i++){
            if(shm->clients[i].active &&
            shm->clients[i].group_name==group_name){
                kill(shm->clients[i].pid, SIGUSR1);
            }
        }

        return 1;
    }
    else return 0;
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

bool check_user_pipe_in(int from, int to, string command){
    ShmClient sender = shm->clients[from];
    ShmClient receiver = shm->clients[to];
    if(from==to) return false;
    if(from < 1 || from > 30 || !shm->clients[from].active){
        string msg = "*** Error: user #" + to_string(from) +" does not exist yet. ***\n";
        send_str(receiver.fd, msg);
        return false;
    }
    else if(!shm->user_pipes[from][to].exist){
        string msg = "*** Error: the pipe #" + to_string(from) +
             "->#" + to_string(to) +
             " does not exist yet. ***\n";
        send_str(receiver.fd, msg);
        return false;
    }
    else{
        string msg = "*** " + string(receiver.name) + " (#" + to_string(receiver.id) + 
                ") just received from " + string(sender.name) + " (#" + to_string(sender.id) + 
                ") by '" + command + "' ***\n";
        broadcast(msg);
        return true;
    }
}
bool check_user_pipe_out(int from, int to, string command){
    ShmClient sender = shm->clients[from];
    ShmClient receiver = shm->clients[to];
    if(from==to) return false;
    if(to < 1 || to > 30 || !shm->clients[to].active){
        string msg = "*** Error: user #" + to_string(to) +" does not exist yet. ***\n";
        send_str(sender.fd, msg);
        return false;

    }
    else if(shm->user_pipes[from][to].exist){
        string msg = "*** Error: the pipe #" + to_string(from) +
             "->#" + to_string(to) +
             " already exists. ***\n";
        send_str(sender.fd, msg);
        return false;
    }
    else {
        string msg = "*** " + string(sender.name) + " (#" + to_string(sender.id) +
             ") just piped '" + command + "' to " +
             string(receiver.name) + " (#" + to_string(receiver.id) +
             ") ***\n";
        broadcast(msg);
        return true;
    }
}

void shell(Session& session, string s){
    string arg;
    string cmd;
    vector<vector<Cmd>> lines;
    int flag;
    int user_pipe_in = -1;
    int user_pipe_out = -1;
    int user_pipe_in_fd=-1;
    int user_pipe_out_fd=-1;
    int dummy_read_fd=-1;
    // set the environment variable PATH to bin/ and ./ initially.
    if(s!=""){
        // cout<<session.current_line_idx<<' '<<to_string(session.id)<<' '<<s<<endl;
        parse_lines(lines, s, user_pipe_in, user_pipe_out);
        // cout<<"User pipe in:"<<to_string(user_pipe_in)<<", out:"<<to_string(user_pipe_out)<<"\n";
        int default_in = STDIN_FILENO;
        int default_out = session.fd;
        int default_err = session.fd;
        for(auto cmds : lines){
            int n = cmds.size(); // how many cmds we need to pipe
            queue<pid_t> pids;
            int prev_read=-1;
            flag = 0;
            if(n == 1 && !cmds[0].argv.empty()){
                flag = builtin_commands(cmds[0].argv, session);
                if(flag == -1) break;
                if(flag == 1){
                    cmds.clear();
                    session.current_line_idx++;
                    continue;
                }
            }

            bool read_from_user_pipe = false;
            bool send_to_user_pipe = false;
            int from, to;
            
            if(user_pipe_in!=-1){
                // cout<<"user_pipe_in!=-1\n";
                from = user_pipe_in;
                to = session.id;
                read_from_user_pipe = check_user_pipe_in(from, to, s); // s is original full command
                if (read_from_user_pipe) {
                    string path = fifo_path(from, to);
                    int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
                    if (fd < 0) {
                        default_in = open("/dev/null", O_RDONLY);
                    } else {
                        user_pipe_in_fd = fd;
                        default_in = user_pipe_in_fd;
                        shm->user_pipes[from][to].exist = false;
                        unlink(path.c_str());
                    }
                } else {
                    default_in = open("/dev/null", O_RDONLY);
                }
            }
            if(user_pipe_out!=-1){
                // cout<<"user_pipe_out!=-1\n";
                from = session.id;
                to = user_pipe_out;
                send_to_user_pipe = check_user_pipe_out(from, to, s); // s is original full command
                if(send_to_user_pipe){
                    shm->user_pipes[from][to].exist = true;
                    string path = fifo_path(from, to);

                    if (mkfifo(path.c_str(), 0666) < 0) {
                        perror("mkfifo");
                        default_out = open("/dev/null", O_WRONLY);
                    } else {
                        shm->user_pipes[from][to].exist = true;
                        dummy_read_fd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
                        int fd = open(path.c_str(), O_WRONLY);
                        if (fd < 0) {
                            default_out = open("/dev/null", O_WRONLY);
                        } else {
                            user_pipe_out_fd = fd;
                            default_out = user_pipe_out_fd;
                        }
                    }
                }
                else{
                    default_out = open("/dev/null", O_WRONLY);
                }
            }
            int ready_np_index = find_ready_numberpipe(session.number_pipes, session.current_line_idx);
            if(ready_np_index!=-1 && session.number_pipes[ready_np_index].write_end_open_in_parent){
                close(session.number_pipes[ready_np_index].pipe_fd[1]);
                session.number_pipes[ready_np_index].write_end_open_in_parent = false;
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
                    target_np = find_numberpipe(session.number_pipes, session.current_line_idx + cmds[i].number_to);
                    if(target_np==nullptr){
                        numberpipe new_np;
                        new_np.target_line = session.current_line_idx + cmds[i].number_to;
                        new_np.pipe_stderr = cmds[i].pipe_stderr;
                        new_np.write_end_open_in_parent = true;
                        if(pipe(new_np.pipe_fd) == -1){
                            perror("number pipe");
                            exit(1);
                        }
                        session.number_pipes.push_back(new_np);
                        target_np = &session.number_pipes.back();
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
                        // cout<<"stdin <- user pipe read "<<to_string(default_in)<<endl;
                        
                        if (dup2(default_in, STDIN_FILENO) == -1) {
                            perror("stdin <- user pipe read");
                            exit(1);
                        }
                        close(default_in);
                        // close(shm->user_pipes[from][to].pipe_fd[1]);
                    }
                    else if(ready_np_index != -1 && i==0){
                        //fprintf(stderr, "number pipe ready: %d current line: %d \n",cli.session.number_pipes[ready_np_index].target_line, cli.session.current_line_idx);
                        if (dup2(session.number_pipes[ready_np_index].pipe_fd[0], STDIN_FILENO) == -1) {
                            perror("stdin <- number pipe read");
                            exit(1);
                        }
                        close(session.number_pipes[ready_np_index].pipe_fd[0]);
                        close(session.number_pipes[ready_np_index].pipe_fd[1]);
                    }
                    else if(prev_read!=-1){
                        // child 2~n: stdin <- pipe read
                        if (dup2(prev_read, STDIN_FILENO) == -1) {
                            perror("stdin <- pipe read");
                            exit(1);
                        }
                        close(prev_read); // close prev_read in child process
                    }
                    if(i == n - 1 && default_out != session.fd){
                        // from = cli.id;
                        // to = user_pipe_out;
                        // cout<<"stdout -> user pipe write\n";
                        
                        if (dup2(default_out, STDOUT_FILENO) == -1) {
                            perror("stdout -> user pipe write");
                            exit(1);
                        }
                        close(default_out);
                        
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
                    for (auto &kv : session.env) {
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
                close(session.number_pipes[ready_np_index].pipe_fd[0]);
                session.number_pipes.erase(session.number_pipes.begin() + ready_np_index);
            }
            if(flag==-1) return;
            session.current_line_idx++;
        }
        
        if(user_pipe_in_fd != -1){
            close(user_pipe_in_fd);
        }
        if(user_pipe_out_fd != -1) {
            close(user_pipe_out_fd);
        }
        if(flag==-1) return;
    }

}

void handle_client(int fd, int id) {
    string buffer;
    Session session;
    session.id = id;
    session.fd = fd;
    session.env["PATH"] = "bin:.";
    char buf[4096];

    prompt(fd);

    while (true) {
        int n = read(fd, buf, sizeof(buf));

        if (n <= 0) {
            logout_broadcast(id);
            remove_client(id);
            close(fd);
            exit(0);
        }

        buffer.append(buf, n);

        size_t pos;
        while ((pos = buffer.find('\n')) != string::npos) {
            string line = buffer.substr(0, pos);
            buffer.erase(0, pos + 1);

            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            if (line == "exit") {
                logout_broadcast(id);
                remove_client(id);
                close(fd);
                exit(0);
            }
            shell(session, line);
            prompt(fd);
        }
    }
}
void handler(int signo){
    if(signo == SIGUSR1){
        write(STDOUT_FILENO, shm->msg, strlen(shm->msg));
    }
}
void sigchld_handler(int signo){
    int saved_errno = errno;
    while (waitpid(-1, nullptr, WNOHANG) > 0) {}
    errno = saved_errno;
}
