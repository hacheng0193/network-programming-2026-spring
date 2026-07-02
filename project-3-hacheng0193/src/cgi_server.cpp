#include <boost/asio.hpp>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <memory>
#include <queue>
#include <map>
#include <cstdlib>

using namespace std;
using boost::asio::ip::tcp;

struct ServerInfo {
    string host;
    string port;
    string file;
    int id;
};

class session;
class Client;

// ====================== utility ======================

string html_escape(const string& s) {
    string r;
    for (char c : s) {
        if (c == '&') r += "&amp;";
        else if (c == '<') r += "&lt;";
        else if (c == '>') r += "&gt;";
        else if (c == '"') r += "&quot;";
        else if (c == '\'') r += "&#39;";
        else if (c == '\n') r += "\\n";
        else if (c == '\r') continue;
        else r += c;
    }
    return r;
}

string url_decode(const string& s) {
    string result;

    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            string hex = s.substr(i + 1, 2);
            char ch = static_cast<char>(strtol(hex.c_str(), nullptr, 16));
            result += ch;
            i += 2;
        } else if (s[i] == '+') {
            result += ' ';
        } else {
            result += s[i];
        }
    }

    return result;
}

// ====================== panel.cgi ======================

string make_panel_html() {
    const int N_SERVERS = 5;

    string host_menu;
    for (int i = 1; i <= 12; i++) {
        string host = "nplinux" + to_string(i);
        host_menu += "<option value=\"" + host + ".cs.nycu.edu.tw\">" + host + "</option>";
    }

    string test_case_menu;
    for (int i = 1; i <= 5; i++) {
        string f = "t" + to_string(i) + ".txt";
        test_case_menu += "<option value=\"" + f + "\">" + f + "</option>";
    }

    string html = R"(
<!DOCTYPE html>
<html lang="en">
  <head>
    <title>NP Project 3 Panel</title>
    <link
      rel="stylesheet"
      href="https://cdn.jsdelivr.net/npm/bootstrap@4.5.3/dist/css/bootstrap.min.css"
    />
    <link
      href="https://fonts.googleapis.com/css?family=Source+Code+Pro"
      rel="stylesheet"
    />
    <link
      rel="icon"
      type="image/png"
      href="https://cdn4.iconfinder.com/data/icons/iconsimple-setting-time/512/dashboard-512.png"
    />
    <style>
      * {
        font-family: 'Source Code Pro', monospace;
      }
    </style>
  </head>
  <body class="bg-secondary pt-5">
    <form action="/console.cgi" method="GET">
      <table class="table mx-auto bg-light" style="width: inherit">
        <thead class="thead-dark">
          <tr>
            <th scope="col">#</th>
            <th scope="col">Host</th>
            <th scope="col">Port</th>
            <th scope="col">Input File</th>
          </tr>
        </thead>
        <tbody>
)";

    for (int i = 0; i < N_SERVERS; i++) {
        html += R"(
          <tr>
            <th scope="row" class="align-middle">Session )" + to_string(i + 1) + R"(</th>
            <td>
              <div class="input-group">
                <select name="h)" + to_string(i) + R"(" class="custom-select">
                  <option></option>
)" + host_menu + R"(
                </select>
                <div class="input-group-append">
                  <span class="input-group-text">.cs.nycu.edu.tw</span>
                </div>
              </div>
            </td>
            <td>
              <input name="p)" + to_string(i) + R"(" type="text" class="form-control" size="5" />
            </td>
            <td>
              <select name="f)" + to_string(i) + R"(" class="custom-select">
                <option></option>
)" + test_case_menu + R"(
              </select>
            </td>
          </tr>
)";
    }

    html += R"(
          <tr>
            <td colspan="3"></td>
            <td>
              <button type="submit" class="btn btn-info btn-block">Run</button>
            </td>
          </tr>
        </tbody>
      </table>
    </form>
  </body>
</html>
)";

    return html;
}

// ====================== console.cgi helpers ======================

vector<ServerInfo> parse_query(const string& qs) {
    vector<string> h(5), p(5), f(5);

    stringstream ss(qs);
    string token;

    while (getline(ss, token, '&')) {
        size_t pos = token.find('=');
        if (pos == string::npos) continue;

        string key = token.substr(0, pos);
        string val = url_decode(token.substr(pos + 1));

        if (key.size() != 2) continue;

        int idx = key[1] - '0';
        if (idx < 0 || idx >= 5) continue;

        if (key[0] == 'h') h[idx] = val;
        else if (key[0] == 'p') p[idx] = val;
        else if (key[0] == 'f') f[idx] = val;
    }

    vector<ServerInfo> res;
    for (int i = 0; i < 5; i++) {
        if (!h[i].empty() && !p[i].empty() && !f[i].empty()) {
            res.push_back({h[i], p[i], f[i], i});
        }
    }

    return res;
}

string make_console_html(const vector<ServerInfo>& servers) {
    string html = R"(
<!DOCTYPE html>
<html lang="en">
  <head>
    <meta charset="UTF-8" />
    <title>NP Project 3 Console</title>
    <link
      rel="stylesheet"
      href="https://cdn.jsdelivr.net/npm/bootstrap@4.5.3/dist/css/bootstrap.min.css"
    />
    <link
      href="https://fonts.googleapis.com/css?family=Source+Code+Pro"
      rel="stylesheet"
    />
    <link
      rel="icon"
      type="image/png"
      href="https://cdn0.iconfinder.com/data/icons/small-n-flat/24/678068-terminal-512.png"
    />
    <style>
      * {
        font-family: 'Source Code Pro', monospace;
        font-size: 1rem !important;
      }
      body {
        background-color: #212529;
      }
      pre {
        color: #cccccc;
      }
      b {
        color: #01b468;
      }
    </style>
  </head>
  <body>
    <table class="table table-dark table-bordered">
      <thead>
        <tr>
)";

    for (const auto& s : servers) {
        html += "<th>" + s.host + ":" + s.port + "</th>";
    }

    html += R"(
        </tr>
      </thead>
      <tbody>
        <tr>
)";

    for (const auto& s : servers) {
        html += "<td><pre id=\"s" + to_string(s.id) + "\"></pre></td>";
    }

    html += R"(
        </tr>
      </tbody>
    </table>
  </body>
</html>
)";

    return html;
}

// ====================== session declaration ======================

class session : public enable_shared_from_this<session> {
public:
    session(boost::asio::io_context& io_context, tcp::socket socket);

    void start();
    void write_to_browser(const string& msg);
    void output_shell(int id, const string& content);
    void output_command(int id, const string& content);

private:
    struct HttpRequest {
        string method;
        string uri;
        string path;
        string query;
        string protocol;
        string host;
    };

    void read_request();
    void handle_request(const string& raw_request);
    HttpRequest parse_http_request(const string& raw_request);
    void close_socket();

    boost::asio::io_context& io_context_;
    tcp::socket socket_;
    boost::asio::streambuf buffer_;
    vector<shared_ptr<Client>> clients_;
};

// ====================== Client definition ======================

class Client : public enable_shared_from_this<Client> {
private:
    tcp::resolver resolver_;
    tcp::socket socket_;
    shared_ptr<session> owner_;
    ServerInfo info_;
    char data_[4096];
    queue<string> commands_;

public:
    Client(boost::asio::io_context& io_context,
           shared_ptr<session> owner,
           const ServerInfo& info)
        : resolver_(io_context),
          socket_(io_context),
          owner_(owner),
          info_(info) {
        ifstream file("test_case/" + info_.file);
        string line;

        while (getline(file, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            commands_.push(line + "\n");
        }
    }

    void start() {
        auto self = shared_from_this();

        resolver_.async_resolve(
            info_.host,
            info_.port,
            [this, self](boost::system::error_code ec,
                         tcp::resolver::results_type endpoints) {
                if (!ec) {
                    boost::asio::async_connect(
                        socket_,
                        endpoints,
                        [this, self](boost::system::error_code ec, tcp::endpoint) {
                            if (!ec) {
                                do_read();
                            }
                        });
                }
            });
    }

private:
    void do_read() {
        auto self = shared_from_this();

        socket_.async_read_some(
            boost::asio::buffer(data_, sizeof(data_)),
            [this, self](boost::system::error_code ec, size_t len) {
                if (!ec) {
                    string msg(data_, len);
                    cout<<"Read: "<<msg<<"\n";
                    owner_->output_shell(info_.id, msg);
                    

                    if (msg.find("% ") != string::npos) {
                        do_write();
                    }

                    do_read();
                }
            });
    }

    void do_write() {
        if (commands_.empty()) return;

        string cmd = commands_.front();
        commands_.pop();
        cout<<"Write: "<<cmd<<"\n";
        owner_->output_command(info_.id, cmd);
        

        auto self = shared_from_this();
        auto data = make_shared<string>(cmd);

        boost::asio::async_write(
            socket_,
            boost::asio::buffer(*data),
            [this, self, data](boost::system::error_code ec, size_t) {
                if (ec) {
                    socket_.close();
                }
            });
    }
};

// ====================== session implementation ======================

session::session(boost::asio::io_context& io_context, tcp::socket socket)
    : io_context_(io_context),
      socket_(move(socket)) {
}

void session::start() {
    read_request();
}

void session::read_request() {
    auto self = shared_from_this();

    boost::asio::async_read_until(
        socket_,
        buffer_,
        "\r\n\r\n",
        [this, self](boost::system::error_code ec, size_t length) {
            if (ec) {
                close_socket();
                return;
            }

            string raw_request;
            raw_request.resize(length);

            istream is(&buffer_);
            is.read(&raw_request[0], length);

            handle_request(raw_request);
        });
}

session::HttpRequest session::parse_http_request(const string& raw_request) {
    HttpRequest req;

    istringstream ss(raw_request);
    string request_line;
    getline(ss, request_line);

    if (!request_line.empty() && request_line.back() == '\r') {
        request_line.pop_back();
    }

    string uri_with_query;
    stringstream line_ss(request_line);
    line_ss >> req.method >> uri_with_query >> req.protocol;

    req.uri = uri_with_query;

    size_t qpos = uri_with_query.find('?');
    if (qpos == string::npos) {
        req.path = uri_with_query;
        req.query = "";
    } else {
        req.path = uri_with_query.substr(0, qpos);
        req.query = uri_with_query.substr(qpos + 1);
    }

    string line;
    while (getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        size_t pos = line.find(':');
        if (pos == string::npos) continue;

        string key = line.substr(0, pos);
        string value = line.substr(pos + 1);

        while (!value.empty() && value.front() == ' ') {
            value.erase(value.begin());
        }

        if (key == "Host") {
            req.host = value;
        }
    }

    return req;
}

void session::handle_request(const string& raw_request) {
    HttpRequest req = parse_http_request(raw_request);

    if (req.method != "GET") {
        string response =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html\r\n"
            "Connection: close\r\n"
            "\r\n"
            "<h1>Only GET is supported</h1>";

        write_to_browser(response);
        close_socket();
        return;
    }

    if (req.path == "/" || req.path == "/panel.cgi") {
        string response =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html\r\n"
            "Connection: close\r\n"
            "\r\n" +
            make_panel_html();

        write_to_browser(response);
        close_socket();
        return;
    }

    if (req.path == "/console.cgi") {
        vector<ServerInfo> servers = parse_query(req.query);

        string response =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html\r\n"
            "\r\n" +
            make_console_html(servers);

        write_to_browser(response);

        auto self = shared_from_this();

        for (const auto& s : servers) {
            auto client = make_shared<Client>(io_context_, self, s);
            clients_.push_back(client);
            client->start();
        }

        return;
    }

    string response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html\r\n"
        "Connection: close\r\n"
        "\r\n"
        "<h1>404 Not Found</h1>";

    write_to_browser(response);
    close_socket();
}

void session::write_to_browser(const string& msg) {
    auto self = shared_from_this();
    auto data = make_shared<string>(msg);

    boost::asio::async_write(
        socket_,
        boost::asio::buffer(*data),
        [this, self, data](boost::system::error_code ec, size_t) {
            if (ec) {
                close_socket();
            }
        });
}

void session::output_shell(int id, const string& content) {
    string msg =
        "<script>document.getElementById('s" + to_string(id) +
        "').innerHTML += '" + html_escape(content) + "';</script>\n";

    write_to_browser(msg);
}

void session::output_command(int id, const string& content) {
    string msg =
        "<script>document.getElementById('s" + to_string(id) +
        "').innerHTML += '<b>" + html_escape(content) + "</b>';</script>\n";

    write_to_browser(msg);
}

void session::close_socket() {
    boost::system::error_code ignored_ec;
    socket_.shutdown(tcp::socket::shutdown_both, ignored_ec);
    socket_.close(ignored_ec);
}

// ====================== server ======================

class server {
public:
    server(boost::asio::io_context& io_context, short port)
        : io_context_(io_context),
          acceptor_(io_context, tcp::endpoint(tcp::v4(), port)) {
        do_accept();
    }

private:
    void do_accept() {
        acceptor_.async_accept(
            [this](boost::system::error_code ec, tcp::socket socket) {
                if (!ec) {
                    make_shared<session>(io_context_, move(socket))->start();
                }

                do_accept();
            });
    }

    boost::asio::io_context& io_context_;
    tcp::acceptor acceptor_;
};

// ====================== main ======================

int main(int argc, char* argv[]) {
    try {
        if (argc != 2) {
            cerr << "Usage: cgi_server.exe [port]\n";
            return 1;
        }

        boost::asio::io_context io_context;
        int port = atoi(argv[1]);
        server s(io_context, port);

        cerr << "Starting CGI server on port " << port << "...\n";
        io_context.run();
    } catch (exception& e) {
        cerr << "Exception: " << e.what() << "\n";
        return 1;
    }

    return 0;
}