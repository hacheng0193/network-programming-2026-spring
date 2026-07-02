#include <boost/asio.hpp>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <memory>
#include <cstdlib>
#include <thread>
#include <chrono>
#include <queue>

using namespace std;
using boost::asio::ip::tcp;

boost::asio::io_context io_context;

struct ServerInfo {
    string host, port, file;
    int id;
};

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

void output_shell(int id, const string& content) {
    cout << "<script>document.getElementById('s" << id << "').innerHTML += '"
         << html_escape(content) << "';</script>" << endl;
    cout.flush();
}

void output_command(int id, const string& content) {
    cout << "<script>document.getElementById('s" << id << "').innerHTML += "
         << "'<b>" << html_escape(content) << "</b>';</script>" << endl;
    cout.flush();
}
void sleep_ms(int ms) {
    this_thread::sleep_for(chrono::milliseconds(ms));
}

vector<ServerInfo> parse_query() {
    string qs = getenv("QUERY_STRING") ? getenv("QUERY_STRING") : "";
    vector<string> h(5), p(5), f(5);

    stringstream ss(qs);
    string token;
    while (getline(ss, token, '&')) {
        auto pos = token.find('=');
        if (pos == string::npos) continue;

        string key = token.substr(0, pos);
        string val = token.substr(pos + 1);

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

void print_html(const vector<ServerInfo>& servers) {
    cout << "Content-type: text/html\r\n\r\n";
    cout << R"(
<!DOCTYPE html>
<html lang="en">
    <head>
        <meta charset="UTF-8" />
        <title>NP Project 3 Console</title>
        <link
        rel="stylesheet"
        href="https://cdn.jsdelivr.net/npm/bootstrap@4.5.3/dist/css/bootstrap.min.css"
        crossorigin="anonymous"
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
                <tr>)";

    for (auto& s : servers) {
        cout << "<th>" << s.host << ":" << s.port << "</th>";
    }

    cout << "</tr></thead><tbody><tr>";

    for (auto& s : servers) {
        cout << "<td><pre id='s" << s.id << "'></pre></td>";
    }

    cout << R"(</tr></tbody></table>
    </body>
    </html>
    )";
    cout.flush();
}

class Client : public enable_shared_from_this<Client> {
private:
    tcp::resolver resolver_;
    tcp::socket socket_;
    ServerInfo info_;
    ifstream file_;
    char data_[4096];
    queue<string> commands_;

public:
    Client(ServerInfo info)
        : resolver_(io_context), socket_(io_context), info_(info) {
            file_.open("test_case/" + info_.file);
            string line;

            while (getline(file_, line)) {
                commands_.push(line + "\n");
            }
        }

    void start() {
        auto self = shared_from_this();

        resolver_.async_resolve(info_.host, info_.port,
            [this, self](boost::system::error_code ec, tcp::resolver::results_type endpoints) {
                if (!ec) {
                    boost::asio::async_connect(socket_, endpoints,
                        [this, self](boost::system::error_code ec, tcp::endpoint) {
                            if (!ec) do_read();
                        });
                }
            });
        
    }
    void sample_console(){
        while(!commands_.empty()){
            string cmd = commands_.front();
            commands_.pop();
            output_shell(info_.id, "% ");
            output_command(info_.id, cmd);
            sleep_ms(500);
        }
        
    }
    void do_read() {
        auto self = shared_from_this();

        socket_.async_read_some(boost::asio::buffer(data_, sizeof(data_)),
            [this, self](boost::system::error_code ec, size_t len) {
                if (!ec) {
                    string msg(data_, len);
                    output_shell(info_.id, msg);
                    if (msg.find("% ") != string::npos) {
                        do_write();
                    }
                    do_read();
                }
            });
    }

    void do_write() {
        if(commands_.empty()) return;
        string cmd = commands_.front();
        commands_.pop();

        output_command(info_.id, cmd);

        auto self = shared_from_this();

        boost::asio::async_write(socket_, boost::asio::buffer(cmd),
            [this, self](boost::system::error_code ec, size_t) {
                if (ec) {
                    socket_.close();
                }
            });
    }
};
void print_error_html() {
    cout << "Content-type: text/html\r\n\r\n";
    cout << R"(
<!DOCTYPE html>
<html>
<head>
    <meta charset="UTF-8">
    <title>403 Forbidden</title>
</head>
<body>
    <h1>403 Forbidden</h1>
    <p>Please access this page from panel.cgi.</p>
</body>
</html>
)";
cout.flush();
}
int main() {
    auto servers = parse_query();
    const char* referer = getenv("HTTP_REFERER");

    if (referer == nullptr || std::string(referer).find("/panel.cgi") == std::string::npos) {
        print_error_html();
        return 0;
    }

    if (servers.empty()) {
        print_error_html();
        return 0;
    }
    print_html(servers);

    for (auto& s : servers) {
        make_shared<Client>(s)->start();
    }

    io_context.run();
    return 0;
}