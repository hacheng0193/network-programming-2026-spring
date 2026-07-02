#include <boost/asio.hpp>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>
#include <fstream>
#include <string>
#include <sstream>
#include <map>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>

using boost::asio::ip::tcp;
using namespace std;
unordered_map<string, int> ip_count;
unordered_map<pid_t, string> pid_to_ip;

const int MAX_CONN_PER_IP = 2;

struct FirewallRule{
    unsigned char command; // connect(c), bind(b);
    string ip_pat;
};

struct SocksRequest {
    unsigned char vn;
    unsigned char cd; // connect(cd=1) or bind(cd=2)
    unsigned int src_port;
    unsigned int dst_port;
    string src_ip;
    string dst_ip;
    string user_id;
    string domain_name;
    string command;
    string reply; // ACCEPT or REJECT
    bool is_socks4a;
};

vector<string> split_ip(const string& ip){
    vector<string> parts;
    stringstream ss(ip);
    string item;

    while (getline(ss, item, '.')) {
        parts.push_back(item);
    }

    return parts;
}

bool ip_match(const string& pattern, const string& ip){
    auto p = split_ip(pattern);
    auto x = split_ip(ip);

    if (p.size() != 4 || x.size() != 4) {
        return false;
    }

    for (int i = 0; i < 4; ++i) {
        if (p[i] == "*") {
            continue;
        }

        if (p[i] != x[i]) {
            return false;
        }
    }

    return true;
}
vector<FirewallRule> load_firewall_rules(){
    vector<FirewallRule> rules;

    ifstream file("socks.conf");

    string action;
    unsigned char command;
    string ip_pat;

    while (file >> action >> command >> ip_pat) {
        if (action == "permit" && (command == 'c' || command == 'b')) {
            rules.push_back({command, ip_pat});
        }
    }

    return rules;
}
bool check_firewall(unsigned char command, const string& dst_ip){
    auto rules = load_firewall_rules();

    for (const auto& rule : rules) {
        if (rule.command == command && ip_match(rule.ip_pat, dst_ip)) {
            return true;
        }
    }

    return false;
}
class SocksSession
    : public enable_shared_from_this<SocksSession>{
public:
    SocksSession(boost::asio::io_context& io_context, tcp::socket socket)
        : io_context_(io_context),
          client_socket_(move(socket)),
          remote_socket_(io_context),
          resolver_(io_context), 
          bind_acceptor_(io_context)
    {
    }

    void start()
    {
        try {
            auto ep = client_socket_.remote_endpoint();
            req_.src_ip = ep.address().to_string();
            req_.src_port = int(ep.port());
            // cerr << "[child " << getpid() << "] client " << ep.address().to_string() << ":" << ep.port() << endl;
        } catch (const exception& e) {
            // cerr << "remote_endpoint error: " << e.what() << endl;
        }
        read_socks4_header();
    }

private:

    void read_socks4_header(){
        auto self(shared_from_this());
        boost::asio::async_read(
            client_socket_, 
            boost::asio::buffer(header_, 8),
            [this, self](boost::system::error_code ec, size_t /*length*/)
            {
            if (!ec)
            {
                if (!ec)
                {
                    // cerr << "[child " << getpid() << "] received " << length << " bytes\n";
                    // cerr << string(header_) << endl;
                }
                parse_socks4_header();
                read_user_id();
            }
            });
    }
    void parse_socks4_header(){
        req_.vn = header_[0];
        req_.cd = header_[1];

        req_.dst_port =
            int(header_[2]) * 256 + int(header_[3]);

        unsigned char ip1 = header_[4];
        unsigned char ip2 = header_[5];
        unsigned char ip3 = header_[6];
        unsigned char ip4 = header_[7];

        req_.dst_ip =
            to_string(ip1) + "." +
            to_string(ip2) + "." +
            to_string(ip3) + "." +
            to_string(ip4);
        if(req_.cd==1) req_.command = "CONNECT";
        else if(req_.cd==2) req_.command = "BIND";
        req_.is_socks4a = (ip1 == 0 && ip2 == 0 && ip3 == 0 && ip4 != 0);
    }
    void read_user_id(){
        auto self = shared_from_this();

        boost::asio::async_read_until(
        client_socket_,
        request_buf_,
        '\0',
        [this, self](boost::system::error_code ec, size_t /*length*/)
        {
            if (ec) {
                // cerr << "read userid error: " << ec.message() << endl;
                close();
                return;
            }

            istream is(&request_buf_);
            getline(is, req_.user_id, '\0');

            // cerr << "USERID: " << req_.user_id << endl;
            if (req_.is_socks4a) {
                read_domain_name();
            } else {
                process_request();
            }
            
        });
    }
    void read_domain_name(){
        auto self = shared_from_this();
        boost::asio::async_read_until(
        client_socket_,
        request_buf_,
        '\0',
        [this, self](boost::system::error_code ec, size_t /*length*/)
        {
            if (ec) {
                // cerr << "read domain name error: " << ec.message() << endl;
                close();
                return;
            }

            istream is(&request_buf_);
            getline(is, req_.domain_name, '\0');

            // cerr << "Domain Name: " << req_.domain_name << endl;

            process_request();
            
        });
    }
    void process_request(){

        bool permit;
        if(req_.cd==1) {
            req_.command = "CONNECT";
            permit = check_firewall('c', req_.dst_ip);
        }
        else if(req_.cd==2) {
            req_.command = "BIND";
            permit = check_firewall('b', req_.dst_ip);
        }
        if (!permit) {
            print_socks_info("Reject");
            send_socks_reply(91, true);
            return;
        }

        if (req_.cd == 1) {
            do_connect();
        } else if (req_.cd == 2) {
            // Step 8 再做 BIND
            do_bind();
        }

        
        // cerr << "VN=" << (int)req_.vn << "\n";
        // cerr << "CD=" << (int)req_.cd << "\n";
        // cerr << "DSTIP=" << req_.dst_ip << "\n";
        // cerr << "DPORT=" << req_.dst_port << "\n";
        // cerr << "USERID=" << req_.user_id << "\n";
        // cerr << "SOCKS4A=" << req_.is_socks4a << "\n";
        
        if (req_.is_socks4a) {
            // cerr << "DOMAIN: " << req_.domain_name << endl;
        }

        // cerr << "==========================" << endl;
        
        
    }
    void print_socks_info(const string& reply){
        cout << "===== SOCKS4 REQUEST =====" << "\n";
        cout << "<S_IP>: " << req_.src_ip << "\n";
        cout << "<S_PORT>: " << req_.src_port << "\n";
        cout << "<D_IP>: " << req_.dst_ip << "\n";
        cout << "<D_PORT>: " << req_.dst_port << "\n";
        cout << "<Command>: " << req_.command << "\n";
        cout << "<Reply>: " << reply << "\n";
        cout << "==========================" << "\n";
        cout << flush;
    }
    void send_socks_reply(unsigned char reply_code, bool close_after_send){
        auto self = shared_from_this();

        auto reply = make_shared<array<unsigned char, 8>>();
        

        (*reply)[0] = 0;
        (*reply)[1] = reply_code;

        if(req_.cd==1){
            (*reply)[2] = 0;
            (*reply)[3] = 0;
            (*reply)[4] = 0;
            (*reply)[5] = 0;
            (*reply)[6] = 0;
            (*reply)[7] = 0;
        }
        else {
            auto bind_ip = split_ip(req_.dst_ip);
            auto bind_port = req_.dst_port;
            (*reply)[2] = static_cast<unsigned char>((bind_port >> 8) & 0xff);
            (*reply)[3] = static_cast<unsigned char>(bind_port & 0xff);

            (*reply)[4] = static_cast<unsigned char>(stoi(bind_ip[0]));
            (*reply)[5] = static_cast<unsigned char>(stoi(bind_ip[1]));
            (*reply)[6] = static_cast<unsigned char>(stoi(bind_ip[2]));
            (*reply)[7] = static_cast<unsigned char>(stoi(bind_ip[3]));
        }
        boost::asio::async_write(
            client_socket_, 
            boost::asio::buffer(*reply),
            [this, self, reply, close_after_send](boost::system::error_code ec, size_t)
            {
                if (ec) {
                    // cerr << ec.message() <<endl;
                    close();
                    return;
                }

                if (close_after_send) {
                    close();
                    return;
                }

                // reply_code == 90 時，之後會進 CONNECT relay 或 BIND 流程
                start_relay();
            });
    }
    void send_first_bind_reply(unsigned char reply_code,unsigned short bind_port,string bind_ip,bool close_after_send){
        auto self = shared_from_this();

        auto reply = make_shared<array<unsigned char, 8>>();

        (*reply)[0] = 0;
        (*reply)[1] = reply_code;

        (*reply)[2] = static_cast<unsigned char>((bind_port >> 8) & 0xff);
        (*reply)[3] = static_cast<unsigned char>(bind_port & 0xff);

        auto ip = split_ip(bind_ip);
        (*reply)[4] = static_cast<unsigned char>(stoi(ip[0]));
        (*reply)[5] = static_cast<unsigned char>(stoi(ip[1]));
        (*reply)[6] = static_cast<unsigned char>(stoi(ip[2]));
        (*reply)[7] = static_cast<unsigned char>(stoi(ip[3]));

        boost::asio::async_write(
            client_socket_,
            boost::asio::buffer(*reply),
            [this, self, reply, close_after_send](boost::system::error_code ec, size_t)
            {
                if (ec) {
                    close();
                    return;
                }

                if (close_after_send) {
                    close();
                    return;
                }
                wait_bind_connection();
            });
    }
    void send_second_bind_reply(unsigned char reply_code,unsigned short bind_port,string bind_ip,bool close_after_send){
        auto self = shared_from_this();

        auto reply = make_shared<array<unsigned char, 8>>();

        (*reply)[0] = 0;
        (*reply)[1] = reply_code;

        (*reply)[2] = static_cast<unsigned char>((bind_port >> 8) & 0xff);
        (*reply)[3] = static_cast<unsigned char>(bind_port & 0xff);

        auto ip = split_ip(bind_ip);
        (*reply)[4] = static_cast<unsigned char>(stoi(ip[0]));
        (*reply)[5] = static_cast<unsigned char>(stoi(ip[1]));
        (*reply)[6] = static_cast<unsigned char>(stoi(ip[2]));
        (*reply)[7] = static_cast<unsigned char>(stoi(ip[3]));

        boost::asio::async_write(
            client_socket_,
            boost::asio::buffer(*reply),
            [this, self, reply, close_after_send](boost::system::error_code ec, size_t)
            {
                if (ec) {
                    close();
                    return;
                }

                if (close_after_send) {
                    close();
                    return;
                }
                start_relay();
            });
    }
    void wait_bind_connection(){
        auto self = shared_from_this();

        bind_acceptor_.async_accept(
            remote_socket_,
            [this, self](boost::system::error_code ec)
            {
                if (ec) {
                    send_socks_reply(
                        91,
                        true
                    );
                    return;
                }

                unsigned int bind_port = bind_acceptor_.local_endpoint().port();

                string peer_ip = remote_socket_.remote_endpoint().address().to_string();
                if (peer_ip != req_.dst_ip) {
                    send_socks_reply(
                        91,
                        true
                    );
                    return;
                }

                send_second_bind_reply(
                    90,
                    bind_port,
                    "0.0.0.0",
                    false
                );
            });
    }
    void close() {
        boost::system::error_code ignored;
        client_socket_.shutdown(tcp::socket::shutdown_both, ignored);
        client_socket_.close(ignored);
        remote_socket_.shutdown(tcp::socket::shutdown_both, ignored);
        remote_socket_.close(ignored);
    }
    void do_connect(){
        auto self = shared_from_this();

        string host = req_.is_socks4a ? req_.domain_name : req_.dst_ip;
        string port = to_string(req_.dst_port);
        // cerr << "DST="<<host <<":"<<port<<endl;
        resolver_.async_resolve(
            host,
            port,
            [this, self](boost::system::error_code ec, tcp::resolver::results_type endpoints)
            {
                if (ec) {
                    // cerr << ec.message() <<endl;
                    print_socks_info("Reject");
                    send_socks_reply(91, true);
                    return;
                }
                else {
                    auto ep = *endpoints.begin();
                    req_.dst_ip = ep.endpoint().address().to_string();
                    // cerr << "Resolved ip="<<req_.dst_ip<<endl;
                    boost::asio::async_connect(remote_socket_, endpoints,
                        [this, self](boost::system::error_code ec, tcp::endpoint) {
                        if (ec) {
                            // cerr << ec.message() <<endl;
                            print_socks_info("Reject");
                            send_socks_reply(91, true);
                            return;
                        }
                        
                        print_socks_info("Accept");

                        // CONNECT 成功後才送 90
                        send_socks_reply(90, false);
                    });
                }
            });
    }

    void start_relay(){
        read_from_client();
        read_from_remote();
    }
    void read_from_client(){
        auto self = shared_from_this();

        client_socket_.async_read_some(
            boost::asio::buffer(client_to_remote_buf_),
            [this, self](boost::system::error_code ec, size_t length)
            {
                if (ec) {
                    close();
                    return;
                }

                write_to_remote(length);
            });
    }

    void write_to_remote(size_t length){
        auto self = shared_from_this();

        boost::asio::async_write(
            remote_socket_,
            boost::asio::buffer(client_to_remote_buf_, length),
            [this, self](boost::system::error_code ec, size_t)
            {
                if (ec) {
                    close();
                    return;
                }

                // 寫完後繼續讀 client
                read_from_client();
            });
    }

    void read_from_remote(){
        auto self = shared_from_this();

        remote_socket_.async_read_some(
            boost::asio::buffer(remote_to_client_buf_),
            [this, self](boost::system::error_code ec, size_t length)
            {
                if (ec) {
                    close();
                    return;
                }

                write_to_client(length);
            });
    }

    void write_to_client(size_t length){
        auto self = shared_from_this();

        boost::asio::async_write(
            client_socket_,
            boost::asio::buffer(remote_to_client_buf_, length),
            [this, self](boost::system::error_code ec, size_t)
            {
                if (ec) {
                    close();
                    return;
                }
                read_from_remote();
            });
    }

    void do_bind(){
        auto self = shared_from_this();

        boost::system::error_code ec;

        tcp::endpoint bind_ep(tcp::v4(), 0);  // port 0: os will allocate port

        bind_acceptor_.open(bind_ep.protocol(), ec);
        if (ec) {
            print_socks_info("Reject");
            send_socks_reply(91, true);
            return;
        }

        bind_acceptor_.set_option(tcp::acceptor::reuse_address(true), ec);

        bind_acceptor_.bind(bind_ep, ec);
        if (ec) {
            print_socks_info("Reject");
            send_socks_reply(91, true);
            return;
        }

        bind_acceptor_.listen(boost::asio::socket_base::max_listen_connections, ec);
        if (ec) {
            print_socks_info("Reject");
            send_socks_reply(91, true);
            return;
        }

        unsigned short bind_port = bind_acceptor_.local_endpoint().port();

        print_socks_info("Accept");

        send_first_bind_reply(
            90,
            bind_port,
            "0.0.0.0",
            false
        );
    }
    boost::asio::io_context& io_context_;
    tcp::socket client_socket_;
    tcp::socket remote_socket_;
    tcp::resolver resolver_;
    tcp::acceptor bind_acceptor_;
    boost::asio::streambuf request_buf_;
    unsigned char header_[8];
    SocksRequest req_;

    enum { max_length = 8192 };

    unsigned char client_to_remote_buf_[max_length+1];
    unsigned char remote_to_client_buf_[max_length+1];
};

class SocksServer {
public:
    SocksServer(boost::asio::io_context& io_context, short port)
        : io_context_(io_context), acceptor_(io_context, tcp::endpoint(tcp::v4(), port))
    {
    }
    void start(){
        do_accept();
    }

private:
    void do_accept()
    {
        auto socket = make_shared<tcp::socket>(io_context_);
        acceptor_.async_accept(
            *socket,
            [this, socket](boost::system::error_code ec)
            {
                if (!ec)
                {
                    string client_ip = socket->remote_endpoint().address().to_string();

                    if (ip_count[client_ip] >= MAX_CONN_PER_IP) {
                        socket->close();
                        cout<<"More than 2 connections from same ip\n";
                        do_accept();
                        return;
                    }

                    ip_count[client_ip]++;
                    io_context_.notify_fork(boost::asio::io_context::fork_prepare);

                    pid_t pid = fork();

                    if (pid < 0) {
                        io_context_.notify_fork(boost::asio::io_context::fork_parent);
                        // cerr << "fork failed\n";
                        socket->close();
                    } else if (pid == 0) {
                        // child process
                        io_context_.notify_fork(boost::asio::io_context::fork_child);

                        acceptor_.close();

                        make_shared<SocksSession>(io_context_, move(*socket))->start();
                        return;
                    } else {
                        // parent process
                        io_context_.notify_fork(boost::asio::io_context::fork_parent);

                        socket->close();

                        // parent 繼續 accept 下一個 client
                        do_accept();
                    }
                }
                else {
                    // cerr << "accept error: " << ec.message() << endl;
                    do_accept();
                }
            });
    }
    boost::asio::io_context& io_context_;
    tcp::acceptor acceptor_;
};

void child_handler(int) {
    while (waitpid(-1, nullptr, WNOHANG) > 0) {
    }
}
int main(int argc, char* argv[])
{
    if (argc != 2) {
        // cerr << "Usage: ./socks_server <port>\n";
        return 1;
    }

    signal(SIGCHLD, child_handler);

    try {
        boost::asio::io_context io_context;

        int port = static_cast<int>(atoi(argv[1]));

        SocksServer server(io_context, port);
        server.start();

        // cerr << "SOCKS server listening on port " << port << endl;

        io_context.run();
    } catch (const exception& e) {
        // cerr << "server error: " << e.what() << endl;
        return 1;
    }

    return 0;
}