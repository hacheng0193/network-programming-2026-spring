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
using namespace std;    

int builtin_commands(vector<string> &v){ // -1: exit, 1: continue, 0: nothing happen
    // Built-in command "exit", "setenv", "printenv"
    if(v[0]=="exit") {
        return -1;
    }
    // setenv [var] [value]
    else if(v[0]=="setenv"){
        // printf("Set environment variable: %s=%s\n", var.c_str(), value.c_str());
        setenv(v[1].c_str(), v[2].c_str(), 1);
        return 1;
    }
    // printenv [var]
    else if(v[0]=="printenv"){
        char* value = getenv(v[1].c_str());
        if(value){
            printf("%s\n", value);
        }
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
struct Cmd {
    vector<string> argv;
    bool ordinary_pipe = false;   // |
    bool number_pipe = false;     // |N or !N
    int number_to = 0;
    bool pipe_stderr = false;     // !N
    bool redirect = false;        // >
    string filename;
};
struct numberpipe{ // solve number pipe
    int target_line;
    int pipe_fd[2]; // [0] read, [1] write
    bool pipe_stderr;
};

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

void shell(){
    string token="", cmd="", s="", arg="", var="", value="";
    stringstream ss;
    int current_line = 1;
    cout<<"% ";
    vector<Cmd> line;
    vector<vector<Cmd>> lines;
    // priority_queue<numberpipe, vector<numberpipe>, Compare> pq;
    vector<numberpipe> number_pipes;
    int flag;
    // set the environment variable PATH to bin/ and ./ initially.
    setenv("PATH", "bin:.", 1);
    while(getline(cin, s)){
        if(s==""){
            // cout<<current_line<<" % ";
            cout<<"% ";
            continue;
        }
        ss.str(""); // Clear the stringstream
        ss.clear(); // Clear any error flags
        ss<<s;
        // parse cmd lines
        Cmd cur_cmds;
        while(ss>>token){
            if(token=="|"){// |, |2, |!2 
                cur_cmds.ordinary_pipe = true;
                line.push_back(cur_cmds);
                cur_cmds = Cmd();
            }
            else if (token[0] == '|' || token[0] == '!') {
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
            else cur_cmds.argv.push_back(token);
        }
        if(token[0]!='|' && token[0]!='!'){
            line.push_back(cur_cmds);
            lines.push_back(line);
        } 
        for(auto cmds : lines){
            int n = cmds.size(); // how many cmds we need to pipe
            queue<pid_t> pids;
            int prev_read=-1;
            flag = 0;
            if(n == 1 && !cmds[0].argv.empty()){
                flag = builtin_commands(cmds[0].argv);
                if(flag == -1) break;
                if(flag == 1){
                    cmds.clear();
                    current_line++;
                    // cout<<current_line<<" % ";
                    continue;
                }
            }
            int ready_np_index = find_ready_numberpipe(number_pipes, current_line);
            if(ready_np_index!=-1){
                close(number_pipes[ready_np_index].pipe_fd[1]);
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
                    target_np = find_numberpipe(number_pipes, current_line + cmds[i].number_to);
                    if(target_np==nullptr){
                        numberpipe new_np;
                        new_np.target_line = current_line + cmds[i].number_to;
                        new_np.pipe_stderr = cmds[i].pipe_stderr;
                        if(pipe(new_np.pipe_fd) == -1){
                            perror("number pipe");
                            exit(1);
                        }
                        number_pipes.push_back(new_np);
                        target_np = &number_pipes.back();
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
                    if(ready_np_index != -1 && i==0){
                        // fprintf(stderr, "number pipe ready: %d current line: %d \n",number_pipes[ready_np_index].target_line, current_line);
                        if (dup2(number_pipes[ready_np_index].pipe_fd[0], STDIN_FILENO) == -1) {
                            perror("stdin <- number pipe read");
                            exit(1);
                        }
                        close(number_pipes[ready_np_index].pipe_fd[0]);
                        close(number_pipes[ready_np_index].pipe_fd[1]);
                    }
                    else if(prev_read!=-1){
                        // child 2~n: stdin <- pipe read
                        if (dup2(prev_read, STDIN_FILENO) == -1) {
                            perror("stdin <- pipe read");
                            exit(1);
                        }
                        close(prev_read); // close prev_read in child process
                    }

                    if(cmds[i].ordinary_pipe){
                        // child 1~n-1: stdout -> pipe write
                        if (dup2(pipefd[1], STDOUT_FILENO) == -1) {
                            perror("stdout -> pipe write");
                            exit(1);
                        }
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
                close(number_pipes[ready_np_index].pipe_fd[0]);
                number_pipes.erase(number_pipes.begin() + ready_np_index);
            }
            if(flag==-1) break;
            current_line++;
        }
        if(flag==-1) break;
        line.clear();
        lines.clear();
        cout<<"% ";
        
    }
}

void sigchld_handler(int signo){
    while(waitpid(-1, NULL, WNOHANG) > 0) {}
}
int main(int argc, char* argv[]){
    if (argc != 2) {
        cerr << "Usage: " << argv[0] << " <port>" << endl;
        exit(1);
    }
    // child zombie handler
    struct sigaction sa;
    sa.sa_handler = sigchld_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGCHLD, &sa, NULL);

    int port = atoi(argv[1]);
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
    while (1) {
        int connfd = accept(listenfd, NULL, NULL);
        if(connfd<0) continue;

        pid_t pid = fork();
        if(pid==0){
            // child
            close(listenfd); // close socket;

            dup2(connfd, STDIN_FILENO);
            dup2(connfd, STDOUT_FILENO);
            dup2(connfd, STDERR_FILENO);
            close(connfd);
            shell();
            exit(0);
        } else if (pid > 0) {
            // parent
            close(connfd); // close client
        }
        
    }

    return 0;
}