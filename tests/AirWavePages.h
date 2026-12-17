#pragma once

// Included only in the WebView2 checks, with an intercepted .invalid origin.
// Keep form posts, redirects and the attachment on separate navigations.
struct AirWavePages {
    static bool enabled() {
        return QCoreApplication::arguments().contains("--paged-report");
    }
    static bool accepts(const QUrl &url) {
        return enabled() && url.scheme() == "https" && url.host() == "stations.invalid" &&
               url.port() == -1 && url.userInfo().isEmpty();
    }
    bool single = QCoreApplication::arguments().contains("--single-report");
    bool existing = QCoreApplication::arguments().contains("--existing-report");
    bool recover = QCoreApplication::arguments().contains("--recover-report");
    bool catalogTest = QCoreApplication::arguments().contains("--catalog-report");
    bool missing = QCoreApplication::arguments().contains("--missing-report");
    bool leavePending = QCoreApplication::arguments().contains("--leave-pending");
    bool removeTest = QCoreApplication::arguments().contains("--delete-reports");
    bool deniedTest = QCoreApplication::arguments().contains("--deny-deletion");
    bool directDelete = QCoreApplication::arguments().contains("--direct-delete");
    bool wrongReview = QCoreApplication::arguments().contains("--wrong-review");
    bool wrongList = QCoreApplication::arguments().contains("--wrong-id-list");
    bool duplicateReview = QCoreApplication::arguments().contains("--duplicate-review");
    bool formattedReview = QCoreApplication::arguments().contains("--formatted-review");
    bool mixedReview = QCoreApplication::arguments().contains("--mixed-review");
    bool multipleApply = QCoreApplication::arguments().contains("--multiple-apply");
    bool conflictReview = QCoreApplication::arguments().contains("--conflict-review");
    bool inlineDelete = QCoreApplication::arguments().contains("--inline-delete");
    bool applyChanges = QCoreApplication::arguments().contains("--apply-changes");
    int reviews = 0;
    int deletes = 0;
    bool definitionOpened = false;
    QTimeZone zone{"America/Los_Angeles"};
    QDateTime clock = QDateTime::currentDateTimeUtc().toTimeZone(zone);
    QDate today = clock.date();
    int submissions = 0, reads = 0, details = 0, downloads = 0;

    void serve(const QString &method, const QUrl &url, int &code, QByteArray &data, QString &headers) {
        const auto path = url.path();
        const auto now = clock.addSecs(existing ? -86400 : single ? -7200 : 7200);
        auto midnight = [&](QDate day) {
            const auto dt = day.startOfDay(zone);
            return day.toString("M/d/yyyy").toUtf8() + " 12:00 AM " + (dt.isDaylightTime() ? "PDT" : "PST");
        };
        const auto start = midnight(today.addDays(-1)), end = midnight(today);
        const QByteArray stamp =
            now.toString("M/d/yyyy h:mm AP").toUtf8() + (now.isDaylightTime() ? " PDT" : " PST");
        const QByteArray title = single ? "Group A" : "Group A, Second &amp; third";
        const QByteArray subject = single ? "SSID Group A" : "(Multiple...)";
        code = 200;
        headers = "Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store";
        data = "<!doctype html><body><header>Log out operator</header><nav>Reports "
               "<a href='/reports_list'>Generated</a><a href='/definitions'>Definitions</a></nav>";
        if (removeTest && path == "/reports_list" && method == "POST" && !directDelete && !inlineDelete) {
            const auto expected = deletes == 0 ? "remove=402,403" : "remove=404";
            if (url.query() != expected || ++reviews != deletes + 1) {
                code = 400;
                return;
            }
            if (formattedReview)
                data += "<h2>Confirm changes</h2><div>Delete the following generated reports:</div>"
                        "<p>Selected items will be permanently removed.</p>";
            data += "<form method='post' action='/apply'>";
            if (!formattedReview)
                data += "<h2>Delete generated reports</h2>";
            if (mixedReview)
                data += "<p>Modify devices</p>";
            if (multipleApply)
                data += "<button>Apply Changes Now</button>";
            if (conflictReview)
                data +=
                    "<table><tr><th>ID</th><th>Title</th></tr>"
                    "<tr><td>402</td><td>Wrong title</td></tr><tr><td>403</td><td>Group A</td></tr></table>";
            else if (wrongReview)
                data += "<ul><li>Report ID: 402</li><li>Report ID: 405</li></ul>";
            else if (wrongList)
                data += "<div>Report IDs: 402, 405</div>";
            else if (formattedReview)
                data += deletes ? "<div>1 item</div>" : "<div>2 items</div>";
            else if (duplicateReview && !deletes)
                data += "<ul><li>Group A</li><li>Group A</li></ul>";
            else if (!deletes)
                data +=
                    "<table><tr><th>ID</th><th>Title</th></tr>"
                    "<tr><td>403</td><td>Group A</td></tr><tr><td>402</td><td>Group A</td></tr></table>";
            else
                data += "<ul><li>Only this run</li></ul>";
            if (applyChanges)
                data +=
                    R"html(<button type="submit" onclick="return confirm('Apply changes?')">Apply Changes</button>)html";
            else
                data += "<input type='submit' value='Apply Changes Now'>";
            data += "<button type='button'>Cancel</button></form>";
        } else if (removeTest && method == "POST" &&
                   (path == "/apply" || (directDelete && path == "/reports_list"))) {
            const auto expected = deletes == 0 ? "remove=402,403" : "remove=404";
            if (wrongReview || wrongList || mixedReview || multipleApply || conflictReview ||
                (directDelete && url.query() != expected) ||
                (!directDelete && !inlineDelete && reviews != deletes + 1) ||
                ++deletes > (deniedTest ? 1 : 2)) {
                code = 400;
                qWarning("Unexpected removal selection");
                return;
            }
            code = 303;
            headers = "Location: https://stations.invalid/reports_list\r\nCache-Control: no-store";
            data.clear();
        } else if (method == "POST" && path == "/run" && ++submissions == 1 && !existing) {
            code = 303;
            headers = "Location: https://stations.invalid/reports_list\r\nCache-Control: no-store";
            if (missing)
                headers.replace("/reports_list", "/confirmation");
            data.clear();
        } else if (method != "GET") {
            code = 400;
        } else if (path == "/confirmation" && missing) {
            data = "<html><body>Request received</body></html>";
        } else if (path == "/index.html") {
            data += "Home";
        } else if (path == "/definitions") {
            definitionOpened = true;
            data += "<a href='/new'>Add</a> New Report Definition<h2>Report definitions:</h2>";
        } else if (path == "/new") {
            QFile file(":/airwave/AirWaveDefinition.html");
            if (!file.open(QIODevice::ReadOnly)) {
                code = 500;
                return;
            }
            data = file.readAll()
                       .replace("/*NETWORKS*/", single ? "A" : "A,B")
                       .replace("/*TIME*/", single ? " 12:00 AM" : " 00:00")
                       .replace("/*TITLE*/", single ? "Group A" : "Group A, Second & third")
                       .replace("/*START*/", today.addDays(-1).toString("MM/dd/yyyy").toUtf8())
                       .replace("/*END*/", today.toString("MM/dd/yyyy").toUtf8());
        } else if (path == "/reports_list" && removeTest) {
            const int stage = deniedTest ? 0 : deletes;
            const bool page2 = url.query() == "page=2";
            if (!stage)
                data += page2 ? "4-5 of 5 Reports Page 2 of 2"
                              : "1-3 of 5 Reports Page 1 of 2 <a href='/reports_list?page=2'>&gt;</a>";
            data +=
                "<h3>Generated reports:</h3><form method='post' action='/reports_list' "
                "onsubmit=\"this.action='/reports_list?remove='+[...this.querySelectorAll('input:checked')].map(b=>b.value).join(',')\">"
                "<table><tr><th></th><th>Generation Time</th><th>Title</th><th>Type</th><th>Subject</th>"
                "<th>User</th><th>Report Start</th><th>Report End</th></tr>";
            auto row = [&](QByteArray id, QByteArray owner, bool pending = false) {
                data += "<tr><td><input name='run' type=checkbox value='" + id + "'></td><td>" +
                        (pending ? QByteArray("Pending") : stamp) + "</td><td><a href='/detail?id=" + id +
                        "'>" + (id == "404" ? "Only this run" : "Group A") +
                        "</a></td><td>Custom</td><td>SSID Group A</td><td>" + owner + "</td><td>" + start +
                        "</td><td>" + end + "</td></tr>";
            };
            if (!page2)
                row("401", "operator", true);
            if (!stage && !page2) {
                row("402", "operator");
                row("403", "teammate");
            }
            if (page2 || stage) {
                if (stage < 2)
                    row("404", "teammate");
                row("405", "operator");
            }
            data +=
                "</table><button type='submit' onclick=\"return confirm('Delete selected reports?')\">Delete</button></form>";
            if (inlineDelete)
                data += R"html(<script>
                document.querySelector('button').onclick=function(){
                    const ids=[...document.querySelectorAll('input:checked')].map(b=>b.value);
                    setTimeout(()=>document.body.insertAdjacentHTML('beforeend',
                        '<div role="dialog"><form method="post" action="/apply">Delete reports<ul>'+
                        ids.map(id=>'<li>Report ID: '+id+'</li>').join('')+
                        '</ul><button>Apply changes now</button></form></div>'),550);
                    return false;
                };
            </script>)html";
        } else if (path == "/reports_list" && !definitionOpened && !submissions) {
            const bool second = url.query() == "page=2";
            data += second ? "3-4 of 4 Reports Page 2 of 2"
                           : "1-2 of 4 Reports Page 1 of 2 <a href='/reports_list?page=2'>&gt;</a>";
            data +=
                "<h3>Generated reports:</h3><table><tr><th></th><th>Generation Time &#9660;</th>"
                "<th>Title</th><th>Type</th><th>Subject</th><th>User</th><th>Report Start</th><th>Report End</th></tr>";
            auto row = [&](QByteArray id, QByteArray time, QByteArray link, QByteArray user) {
                data += "<tr><td><input type=checkbox value='" + id + "'></td><td>" + time + "</td><td>" +
                        link + "</td><td>Custom</td><td>Balcony</td><td>" + user + "</td><td>" + start +
                        "</td><td>" + end + "</td></tr>";
            };
            if (!second) {
                row("401", "Pending", title, "operator");
                row("402", stamp, "<a href='/wrong'>" + title + "</a>", "teammate");
            } else {
                row("403", stamp, "<a href='https://other.invalid/report'>" + title + "</a>", "other");
                row("404", stamp, "<a href='/catalog-detail'>" + title + "</a>", "teammate");
            }
            data += "</table>";
        } else if (path == "/catalog-detail" && catalogTest && !submissions && !definitionOpened &&
                   ++details <= 2) {
            data += "<h2>" + title + " for Balcony</h2>" + start + " to " + end + "<br>Generated on " +
                    stamp + "<br><a href='/pdf'>PDF export</a>";
        } else if (path == "/reports_list" && submissions == (existing ? 0 : 1)) {
            ++reads;
            data +=
                "<h3>Generated reports:</h3><table><tr><th></th><th>Generation Time &#9660;</th>"
                "<th>Title<br><input placeholder='Search'></th><th>Type</th><th>Subject</th><th>User</th>"
                "<th>Report Start</th><th>Report End</th></tr>";
            auto row = [&](QByteArray id, QByteArray time, QByteArray link, QByteArray user) {
                data += "<tr><td><input type=checkbox value='" + id + "'></td><td>" + time + "</td><td>" +
                        link + "</td><td>Custom</td><td>" + subject + "</td><td>" + user + "</td><td>" +
                        start + "</td><td>" + end + "</td></tr>";
            };
            row("401", stamp, "<a href='/wrong?id=401'>" + title + "</a>", "other");
            row("402", "01/01/2020 12:00 AM PST", "<a href='/wrong?id=402'>" + title + "</a>", "operator");
            if (!existing && reads > 1)
                row("403", stamp, "<a href='/wrong?id=403'>" + title + "</a>", "operator");
            if (!url.hasQuery() || (!existing && !leavePending && reads < 3))
                row("404", "Pending", title, "operator");
            else
                row("404", stamp, "<a href='/detail' target='_blank'>" + title + "</a>", "operator");
            data += "</table>";
            if (missing)
                data.replace("SSID Group A", "Unrecognized subject");
            if (single)
                data.replace("Generation Time &#9660;", "Generated Time");
        } else if (path == "/detail" &&
                   reads >= (existing       ? 1
                             : leavePending ? 2
                                            : 3) &&
                   ++details <= (recover ? 2 : 1)) {
            data += "<h2>" + title + " for " + subject + "</h2>" + start + " to " + end +
                    "<br>Generated on " + stamp + "<br><a href='/pdf' target='_blank'>PDF export</a>";
            if (single)
                data += "<a href='/pdf' title='PDF export'><span></span></a>";
        } else if (path == "/pdf" && details == downloads + 1 &&
                   submissions == ((existing || catalogTest) ? 0 : 1) &&
                   ++downloads <= ((recover || catalogTest) ? 2 : 1)) {
            if (recover && downloads == 1) {
                data = "<html>Export unavailable</html>";
                qInfo("Fixture rejected HTML instead of PDF");
                return;
            }
            headers =
                single
                    ? "Content-Type: application/pdf\r\nContent-Disposition: inline"
                    : "Content-Type: application/pdf\r\nContent-Disposition: attachment; filename=report.pdf";
            data.clear();
            QBuffer buffer(&data);
            buffer.open(QIODevice::WriteOnly);
            QPdfWriter writer(&buffer);
            QPainter painter(&writer);
            painter.drawText(100, 500, "Offline attachment");
        } else {
            code = 404;
        }
        if (path != "/favicon.ico")
            qInfo() << "Fixture" << method << path << code;
    }
};
