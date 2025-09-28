// crawler.cpp
// Replaced libcurl with WinHTTP (Windows built-in HTTP client).
// Compile with MSVC (recommended):
// cl /EHsc crawler.cpp /link winhttp.lib

#include <bits/stdc++.h>
#include <unordered_map>
// removed: #include <curl/curl.h>
#include <windows.h>
#include <winhttp.h>
// #include<curl/curl.h>
#include <stdio.h>
#include <regex>
#include <thread>
#include <mutex>
#include <chrono>
#pragma comment(lib, "winhttp.lib") // link the WinHTTP library (MSVC); optional for some build systems

using namespace std;

mutex m; // global mutex used in the program (used for synchronizing some console/file ops)

// -----------------------------------------------------------------------------
// get_page using WinHTTP (Windows API) instead of libcurl
//
// Arguments:
//   url       - full URL, e.g. "https://example.com/path"
//   file_name - path to output file to write HTML/body bytes into
//
// Behavior:
//   - Uses WinHttpCrackUrl to parse the URL
//   - Opens a WinHTTP session, connects to host, sends GET request
//   - Receives response and reads the data in chunks, writing to file
//   - Handles HTTPS if scheme is "https"
// -----------------------------------------------------------------------------
void get_page(const char* url, const char* file_name) {
    // Parse URL into components using WinHttpCrackUrl (handles schema/host/port/path/query)
    URL_COMPONENTS urlComp;
    memset(&urlComp, 0, sizeof(urlComp));
    urlComp.dwStructSize = sizeof(urlComp);

    // allocate space for host/path strings if needed (WinHttpCrackUrl can fill lengths)
    // Provide buffers for host and path
    wchar_t hostName[260];
    wchar_t urlPath[2048];

    urlComp.lpszHostName = hostName;
    urlComp.dwHostNameLength = _countof(hostName);
    urlComp.lpszUrlPath = urlPath;
    urlComp.dwUrlPathLength = _countof(urlPath);

    // Convert input URL (UTF-8 / narrow) to wide string (UTF-16) for WinHTTP APIs
    int needed = MultiByteToWideChar(CP_UTF8, 0, url, -1, NULL, 0);
    if (needed == 0) {
        // Failed conversion; write nothing and return
        return;
    }
    std::wstring wurl(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url, -1, &wurl[0], needed);

    if (!WinHttpCrackUrl(wurl.c_str(), (DWORD)wurl.length(), 0, &urlComp)) {
        // failed to parse URL
        return;
    }

    // Determine scheme and port
    bool useHttps = (urlComp.nScheme == INTERNET_SCHEME_HTTPS);

    // WinHTTP wants host and path in wide-char. urlComp now has length members set.
    // Open a session handle (WinHttpOpen)
    HINTERNET hSession = WinHttpOpen(
        L"CPP-WebCrawler/1.0",                // user agent string
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,    // use default proxy settings
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);

    if (!hSession) {
        return; // couldn't open session
    }

    // Connect to the server (WinHttpConnect)
    HINTERNET hConnect = WinHttpConnect(
        hSession,
        urlComp.lpszHostName,
        (DWORD)urlComp.nPort, // port
        0);

    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return;
    }

    // Prepare the object name (path + query). urlComp.lpszUrlPath contains path and query if present.
    // If dwUrlPathLength is 0, use "/"
    LPCWSTR objectName = (urlComp.dwUrlPathLength > 0) ? urlComp.lpszUrlPath : L"/";

    // Open an HTTP request (WinHttpOpenRequest)
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"GET",                  // HTTP verb
        objectName,              // object name (path + query)
        NULL,                    // version (NULL -> HTTP/1.1)
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        useHttps ? WINHTTP_FLAG_SECURE : 0); // enable SSL/TLS for HTTPS

    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return;
    }

    // Send the request (WinHttpSendRequest)
    BOOL bResults = WinHttpSendRequest(
        hRequest,
        WINHTTP_NO_ADDITIONAL_HEADERS,
        0,
        WINHTTP_NO_REQUEST_DATA,
        0,
        0,
        0);

    if (!bResults) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return;
    }

    // Receive the response (WinHttpReceiveResponse). This actually waits for the response.
    if (!WinHttpReceiveResponse(hRequest, NULL)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return;
    }

    // Open file for writing (binary mode)
    FILE* file = fopen(file_name, "wb");
    if (!file) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return;
    }

    // Read response body in a loop
    DWORD dwSize = 0;
    do {
        // Query how many bytes are available
        if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) {
            break;
        }
        if (dwSize == 0) break; // no more data

        // Allocate buffer and read
        std::vector<char> buffer(dwSize);
        DWORD dwDownloaded = 0;
        if (!WinHttpReadData(hRequest, buffer.data(), dwSize, &dwDownloaded)) {
            break;
        }

        // Write the bytes we actually received to the file
        if (dwDownloaded > 0) {
            fwrite(buffer.data(), 1, dwDownloaded, file);
        }
    } while (dwSize > 0);

    // Cleanup handles and close file
    fclose(file);
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
}

// extract links from the saved HTML file
vector<string> extract_hyperlinks(string html_file_name ){
    string html;               // will accumulate whole file contents
    ifstream read;             // file stream to read the saved HTML
    read.open(html_file_name);

    // read file into string efficiently using iterator
    if (read) {
        std::ostringstream ss;
        ss << read.rdbuf();
        html = ss.str();
    }
    read.close();

    // very simple regex to capture href values in <a href="...">.
    // This is still brittle but left as-is to keep behavior similar to original code.
    static const regex hl_regex( "<a href=\"(.*?)\">", regex_constants::icase );

    vector<string> links; // will hold captured links

    // sregex_token_iterator with index 1 extracts the first capture group of all matches
    copy(sregex_token_iterator(html.begin(), html.end(), hl_regex, 1),
         sregex_token_iterator(),
         back_inserter(links));

    return links;
}

// basic cleaning & validation of collected links
void cleanUp(vector<string>&all_links ){
  vector<string>final_links; // temporary vector for validated links

  for(int i=0;i<all_links.size();i++)
  {
    string one_link = all_links[i];
    string cleaned_link="";

    // trim at first space or double-quote (ASCII 34)
    for(int j=0;j<one_link.length();j++)
    {
      if(one_link[j] == ' ' || one_link[j] == 34 ) break;
      cleaned_link.push_back(one_link[j]);
    }

    // validate the cleaned_link using a regex for URLs
    // If it matches, push it to final_links
    if (regex_match(cleaned_link,regex("((http|https)://)(www.)?[a-zA-Z0-9@:%._\\+~#?&//=]{2,256}\\.[a-z]{2,6}\\b([-a-zA-Z0-9@:%._\\+~#?&//=]*)") )) {
      final_links.push_back(cleaned_link);
    }
  }

  // replace the original vector with the filtered list
  all_links.clear();
  all_links = final_links;
}

// global structure to track visited URLs (so we don't re-visit)
unordered_map<string,bool>visited; // insertion/check O(1) on average

// depth-first crawler implemented recursively
void dfs_crawler(const char* url,const char* file_path,int depth,int bot_id){
  // stop conditions: max depth reached OR URL already visited
  if(depth==4 || visited[url]) return;

  string s = url;          // convert C-string to std::string
  visited[s]=1;            // mark current URL as visited (BUT see race issues below)

  m.lock(); // lock mutex before printing and file write / extraction operations
  cout << "Bot_id: "<< bot_id <<"\tLink: "<< url << endl;

  // download the page to the shared file path
  get_page(url, file_path);

  // parse links from that downloaded file
  vector<string> allLinksData  =  extract_hyperlinks(file_path);

  // clean & validate the links we found
  cleanUp(allLinksData);

  m.unlock(); // release the mutex

  // DFS recursion over each found and validated link
  for(string i : allLinksData){
    // small delay between requests to be polite / avoid fast loops
    std::this_thread::sleep_for(std::chrono::milliseconds(10));

    const char *c = i.c_str();

    // if not visited then recursively crawl it
    if(visited[i]!=1)
      dfs_crawler(c,file_path,depth+1,bot_id);
  }
}

int main(){
  const char *filename = "1.txt"; // single shared file where HTML is stored

  // spawn three threads each starting a DFS crawler at a different root URL
  //thread t1(dfs_crawler,"https://www.tofugu.com/learn-japanese/",filename,0,1);
  //thread t2(dfs_crawler,"https://github.com/",filename,0,2);
  thread t3(dfs_crawler,"https://codeforces.com/",filename,0,3);

  // wait for threads to finish
  t1.join();
  t2.join();
  t3.join();
  return 0;
}