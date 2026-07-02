#include <iostream>
#include <string>
#include <thread>
#include <chrono>

using namespace std;

string html_escape(const string& s) {
    string result;
    for (char c : s) {
        switch (c) {
            case '&': result += "&amp;"; break;
            case '<': result += "&lt;"; break;
            case '>': result += "&gt;"; break;
            case '"': result += "&quot;"; break;
            case '\'': result += "&#39;"; break;
            case '\n': result += "&NewLine;"; break;
            case '\r': break;
            default: result += c; break;
        }
    }
    return result;
}

void output_shell(const string& session, const string& content) {
    string escaped = html_escape(content);

    cout << "<script>"
         << "document.getElementById('" << session << "').innerHTML += '"
         << escaped
         << "';"
         << "</script>" << endl;

    cout.flush();
}

void output_command(const string& session, const string& content) {
    string escaped = html_escape(content);

    cout << "<script>"
         << "document.getElementById('" << session << "').innerHTML += '<b>"
         << escaped
         << "</b>';"
         << "</script>" << endl;

    cout.flush();
}

void sleep_ms(int ms) {
    this_thread::sleep_for(chrono::milliseconds(ms));
}

int main() {
    cout << "Content-type: text/html\r\n\r\n";

    cout << R"(
<!DOCTYPE html>
<html lang="en">
  <head>
    <meta charset="UTF-8" />
    <title>NP Project 4 Sample Console</title>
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
        <tr>
          <th scope="col">nplinux1.cs.nycu.edu.tw:1234</th>
          <th scope="col">nplinux2.cs.nycu.edu.tw:5678</th>
        </tr>
      </thead>
      <tbody>
        <tr>
          <td><pre id="s0" class="mb-0"></pre></td>
          <td><pre id="s1" class="mb-0"></pre></td>
        </tr>
      </tbody>
    </table>
  </body>
</html>
)";

    cout.flush();

    output_shell("s0", "****************************************\n");
    output_shell("s0", "** Welcome to the information server. **\n");
    output_shell("s0", "****************************************\n");
    output_shell("s0", "*** User '(no name)' entered from 140.113.235.234:59894. ***\n");
    output_shell("s0", "% ");

    output_shell("s1", "****************************************\n");
    output_shell("s1", "** Welcome to the information server. **\n");
    output_shell("s1", "****************************************\n");
    output_shell("s1", "*** User '(no name)' entered from 140.113.235.234:59895. ***\n");
    output_shell("s1", "% ");

    sleep_ms(500);
    output_command("s0", "ls\n");

    sleep_ms(500);
    output_shell("s0", "bin\n");

    sleep_ms(500);
    output_shell("s0", "test.html\n");

    sleep_ms(500);
    output_shell("s0", "% ");

    sleep_ms(500);
    output_command("s1", "ls |1\n");

    sleep_ms(500);
    output_command("s0", "exit\n");

    sleep_ms(500);
    output_shell("s1", "% ");

    sleep_ms(500);
    output_command("s1", "number\n");

    sleep_ms(500);
    output_shell("s1", "   1 bin\n");

    sleep_ms(500);
    output_shell("s1", "   2 test.html\n");

    sleep_ms(500);
    output_shell("s1", "% ");

    sleep_ms(500);
    output_command("s1", "exit\n");

    sleep_ms(500);

    return 0;
}