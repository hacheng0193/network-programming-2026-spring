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
#include <array>

using namespace std;
using boost::asio::ip::tcp;

boost::asio::io_context io_context;

struct ServerInfo {
    string host, port, file;
    string socket_host, socker_port;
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
    string sh, sp; // socket host, socket port

    stringstream ss(qs);
    string token;
    while (getline(ss, token, '&')) {
        auto pos = token.find('=');
        if (pos == string::npos) continue;

        string key = token.substr(0, pos);
        string val = token.substr(pos + 1);

        if (key == "sh") {
            sh = val;
        } else if (key == "sp") {
            sp = val;
        } else if (key.size() == 2) {
            int idx = key[1] - '0';
            if (idx < 0 || idx >= 5) continue;

            if (key[0] == 'h') h[idx] = val;
            else if (key[0] == 'p') p[idx] = val;
            else if (key[0] == 'f') f[idx] = val;
        }
    }

    vector<ServerInfo> res;
    for (int i = 0; i < 5; i++) {
        if (!h[i].empty() && !p[i].empty() && !f[i].empty()) {
            res.push_back({h[i], p[i], f[i], sh, sp, i});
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
        <title>NP Project  Console</title>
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
    vector<unsigned char> make_socks4_request(tcp::endpoint dst) {
        vector<unsigned char> req;

        unsigned int port = dst.port();
        auto ip_bytes = dst.address().to_v4().to_bytes();

        req.push_back(4); // VN: SOCKS4
        req.push_back(1); // CD: CONNECT

        req.push_back((port >> 8) & 0xff);
        req.push_back(port & 0xff);

        req.push_back(ip_bytes[0]);
        req.push_back(ip_bytes[1]);
        req.push_back(ip_bytes[2]);
        req.push_back(ip_bytes[3]);

        req.push_back(0); // USERID empty + NULL

        return req;
    }
    void start() {
        auto self = shared_from_this();

        // resolve host
        resolver_.async_resolve(info_.host, info_.port,
            [this, self](boost::system::error_code ec, tcp::resolver::results_type dst_endpoints) {
                if (ec) return;
                tcp::endpoint dst_endpoint = *dst_endpoints.begin();
                // resolve socket
                resolver_.async_resolve(info_.socket_host, info_.socker_port,
                [this, self, dst_endpoint](boost::system::error_code ec, tcp::resolver::results_type sock_endpoints){
                    if (ec) return;
                    // connect socket host
                    boost::asio::async_connect(socket_, sock_endpoints,
                        [this, self, dst_endpoint](boost::system::error_code ec, tcp::endpoint) {
                            if (ec) return;
                            
                            // send SOCKS4_REQUEST CONNECT packet (VN=4, CD=1)
                            auto req = make_shared<vector<unsigned char>>(make_socks4_request(dst_endpoint));
                            boost::asio::async_write(socket_, boost::asio::buffer(*req),
                                [this, self, req](boost::system::error_code ec, size_t) {
                                    if (ec) return;

                                    // read SOCKS4 reply, 8 bytes
                                    auto reply = make_shared<array<unsigned char, 8>>();

                                    boost::asio::async_read(socket_, boost::asio::buffer(*reply),
                                        [this, self, reply](boost::system::error_code ec, size_t) {
                                            if (ec) return;

                                            // SOCKS4 reply:
                                            // reply[0] = VN, reply[1] = CD
                                            // CD 90 means request granted
                                            if ((*reply)[1] == 90) {
                                                do_read();
                                            } else {
                                                socket_.close();
                                            }
                                        });
                                });
                        });
                });
            });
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

int main() {
    auto servers = parse_query();
    print_html(servers);

    for (auto& s : servers) {
        make_shared<Client>(s)->start();
    }

    io_context.run();
    return 0;
}