#include <boost/asio.hpp>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <sstream>
#include <map>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>

using boost::asio::ip::tcp;
using namespace std;



class session
    : public enable_shared_from_this<session>
{
public:
    session(tcp::socket socket)
        : socket_(move(socket))
    {
    }

    void start()
    {
        first_request();
    }

private:
    struct HttpRequest {
        string REQUEST_METHOD;
        string REQUEST_URI;
        string QUERY_STRING;
        string SERVER_PROTOCOL;
        string HTTP_HOST;
        string SERVER_ADDR;
        string SERVER_PORT;
        string REMOTE_ADDR;
        string REMOTE_PORT;
        string HTTP_REFERER;
    };
    HttpRequest parse_http_request(char data_[]) {
        HttpRequest req;

        string raw(data_);

        // Only parse header part
        size_t header_end = raw.find("\r\n\r\n");
        if (header_end != string::npos) {
            raw = raw.substr(0, header_end);
        }

        istringstream ss(raw);

        // Parse request line:
        // GET /console.cgi?h0=... HTTP/1.1
        string request_uri_with_query;
        ss >> req.REQUEST_METHOD >> request_uri_with_query >> req.SERVER_PROTOCOL;

        req.REQUEST_URI = request_uri_with_query;

        // Parse QUERY_STRING from URI
        size_t qpos = request_uri_with_query.find('?');
        if (qpos != string::npos) {
            req.QUERY_STRING = request_uri_with_query.substr(qpos + 1);
        } else {
            req.QUERY_STRING = "";
        }

        // Parse headers
        string line;
        getline(ss, line); // consume rest of first line

        while (getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            size_t colon = line.find(':');
            if (colon == string::npos) {
                continue;
            }

            string key = line.substr(0, colon);
            string value = line.substr(colon + 1);

            // remove leading spaces
            while (!value.empty() && value.front() == ' ') {
                value.erase(value.begin());
            }

            if (key == "Host") {
                req.HTTP_HOST = value;
            }
            if (key == "Referer") {
                req.HTTP_REFERER = value;
            }
        }

        // Socket info
        req.SERVER_ADDR = socket_.local_endpoint().address().to_string();
        req.SERVER_PORT = to_string(socket_.local_endpoint().port());
        req.REMOTE_ADDR = socket_.remote_endpoint().address().to_string();
        req.REMOTE_PORT = to_string(socket_.remote_endpoint().port());
        print_request(req);
        return req;
    }
    void print_request(const HttpRequest& req) {
        cout << "REQUEST_METHOD  = " << req.REQUEST_METHOD << '\n';
        cout << "REQUEST_URI     = " << req.REQUEST_URI << '\n';
        cout << "QUERY_STRING    = " << req.QUERY_STRING << '\n';
        cout << "SERVER_PROTOCOL = " << req.SERVER_PROTOCOL << '\n';
        cout << "HTTP_HOST       = " << req.HTTP_HOST << '\n';
        cout << "SERVER_ADDR     = " << req.SERVER_ADDR << '\n';
        cout << "SERVER_PORT     = " << req.SERVER_PORT << '\n';
        cout << "REMOTE_ADDR     = " << req.REMOTE_ADDR << '\n';
        cout << "REMOTE_PORT     = " << req.REMOTE_PORT << '\n';
        cout << "REFERER         = " << req.HTTP_REFERER << '\n';
        cout<<"=================="<< '\n';
    }
    void first_request()
    {
        auto self(shared_from_this());
        socket_.async_read_some(boost::asio::buffer(data_, max_length),
            [this, self](boost::system::error_code ec, size_t length)
            {
            if (!ec)
            {
                data_[length] = '\0';
                req_ = parse_http_request(data_);
                string response = "HTTP/1.1 200 OK\r\n";
                first_response(response);
            }
            });
    }
    void first_response(const string& str)
    {
        auto self(shared_from_this());
        auto msg = make_shared<string>(str);
        boost::asio::async_write(socket_, boost::asio::buffer(*msg),
            [this, self](boost::system::error_code ec, size_t /*length*/)
            {
            if (!ec)
            {
                execute_cgi(req_);
            }
            });
    }
    void execute_cgi(const HttpRequest& req)
    {
        int client_fd = socket_.native_handle();

        pid_t pid = fork();

        if (pid == 0) {
            setenv("REQUEST_METHOD", req.REQUEST_METHOD.c_str(), 1);
            setenv("REQUEST_URI", req.REQUEST_URI.c_str(), 1);
            setenv("QUERY_STRING", req.QUERY_STRING.c_str(), 1);
            setenv("SERVER_PROTOCOL", req.SERVER_PROTOCOL.c_str(), 1);
            setenv("HTTP_HOST", req.HTTP_HOST.c_str(), 1);
            setenv("SERVER_ADDR", req.SERVER_ADDR.c_str(), 1);
            setenv("SERVER_PORT", req.SERVER_PORT.c_str(), 1);
            setenv("REMOTE_ADDR", req.REMOTE_ADDR.c_str(), 1);
            setenv("REMOTE_PORT", req.REMOTE_PORT.c_str(), 1);
            setenv("HTTP_REFERER", req.HTTP_REFERER.c_str(), 1);
            dup2(client_fd, STDOUT_FILENO);

            string cgi_path = "." + req.REQUEST_URI.substr(0, req.REQUEST_URI.find('?'));
            cout<<cgi_path<<endl;
            execl(cgi_path.c_str(), cgi_path.c_str(), nullptr);

            // perror("execl");
            exit(1);
        }
        else if (pid > 0) {
            socket_.close();
        }
        else {
            perror("fork");
        }
    }

    tcp::socket socket_;
    enum { max_length = 8192 };
    char data_[max_length+1];
    HttpRequest req_;
};

class server 
{
public:
    server(boost::asio::io_context& io_context, short port)
        : acceptor_(io_context, tcp::endpoint(tcp::v4(), port))
    {
        do_accept();
    }

private:
    void do_accept()
    {
        acceptor_.async_accept(
            [this](boost::system::error_code ec, tcp::socket socket)
            {
            if (!ec)
            {
                make_shared<session>(move(socket))->start();
            }

            do_accept();
            });
    }

    tcp::acceptor acceptor_;
};

void child_handler(int) {
    while (waitpid(-1, nullptr, WNOHANG) > 0) {
    }
}
int main(int argc, char* argv[])
{
    signal(SIGCHLD, child_handler);
    try
    {
        if (argc != 2)
        {
        cerr << "Usage: http_server <port>\n";
        return 1;
        }

        boost::asio::io_context io_context;

        server s(io_context, atoi(argv[1]));

        io_context.run();
    }
    catch (exception& e)
    {
        cerr << "Exception: " << e.what() << "\n";
    }

    return 0;
}