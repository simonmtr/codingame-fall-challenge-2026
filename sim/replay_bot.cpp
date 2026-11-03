// Replays recorded commands: reads each turn's input, prints the next line of the file in $REPLAY_CMDS.
#include <fstream>
#include <iostream>
#include <string>
using namespace std;

int main() {
    ifstream rec(getenv("REPLAY_CMDS"));
    string line;
    getline(cin, line);
    int n = stoi(line);
    for (int i = 0; i < n; i++) getline(cin, line);
    while (getline(cin, line)) {  // score line
        for (int i = 0; i < n; i++) getline(cin, line);
        int k;
        for (int part = 0; part < 3; part++) { getline(cin, line); k = stoi(line); for (int i = 0; i < k; i++) getline(cin, line); }
        string cmd;
        if (!getline(rec, cmd)) cmd = "WAIT";
        cout << cmd << endl;
    }
}
