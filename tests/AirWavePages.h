#pragma once

// Included only in the WebView2 checks, with an intercepted .invalid origin.
// Keep form posts, redirects and the attachment on separate navigations.
struct AirWavePages {
    static bool enabled() {
        return QCoreApplication::arguments().contains("--paged-report");
    }
    static bool accepts(const QUrl &url) {
        return enabled() && url.scheme()=="https" && url.host()=="stations.invalid" &&
            url.port()==-1 && url.userInfo().isEmpty();
    }
    bool single=QCoreApplication::arguments().contains("--single-report");
    bool existing=QCoreApplication::arguments().contains("--existing-report");
    bool recover=QCoreApplication::arguments().contains("--recover-report");
    bool catalogTest=QCoreApplication::arguments().contains("--catalog-report");
    bool definitionOpened=false;
    QTimeZone zone{"America/Los_Angeles"};
    QDateTime clock=QDateTime::currentDateTimeUtc().toTimeZone(zone);
    QDate today=clock.date();
    int submissions=0, reads=0, details=0, downloads=0;

    void serve(const QString &method,const QUrl &url,int &code,QByteArray &data,QString &headers) {
        const auto path=url.path();
        const auto now=clock.addSecs(existing ? -86400 : single ? -7200 : 7200);
        auto midnight=[&](QDate day) {
            const auto dt=day.startOfDay(zone);
            return day.toString("M/d/yyyy").toUtf8()+" 12:00 AM "+(dt.isDaylightTime()?"PDT":"PST");
        };
        const auto start=midnight(today.addDays(-1)), end=midnight(today);
        const QByteArray stamp=now.toString("M/d/yyyy h:mm AP").toUtf8()+(now.isDaylightTime()?" PDT":" PST");
        const QByteArray title=single ? "Group A" : "Group A, Second &amp; third";
        const QByteArray subject=single ? "SSID Group A" : "(Multiple...)";
        code=200;
        headers="Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store";
        data="<!doctype html><body><header>Log out operator</header><nav>Reports "
             "<a href='/reports_list'>Generated</a><a href='/definitions'>Definitions</a></nav>";
        if (method=="POST" && path=="/run" && ++submissions==1 && !existing) {
            code=303;
            headers="Location: https://stations.invalid/reports_list\r\nCache-Control: no-store";
            data.clear();
        } else if (method!="GET") {
            code=400;
        } else if (path=="/index.html") {
            data+="Home";
        } else if (path=="/definitions") {
            definitionOpened=true;
            data+="<a href='/new'>Add</a> New Report Definition<h2>Report definitions:</h2>";
        } else if (path=="/new") {
            QFile file(":/airwave/AirWaveDefinition.html");
            if (!file.open(QIODevice::ReadOnly)) { code=500; return; }
            data=file.readAll().replace("/*NETWORKS*/",single?"A":"A,B")
                .replace("/*TIME*/",single?" 12:00 AM":" 00:00")
                .replace("/*TITLE*/",single?"Group A":"Group A, Second & third")
                .replace("/*START*/",today.addDays(-1).toString("MM/dd/yyyy").toUtf8())
                .replace("/*END*/",today.toString("MM/dd/yyyy").toUtf8());
        } else if (path=="/reports_list" && !definitionOpened && !submissions) {
            const bool second=url.query()=="page=2";
            data+=second ? "3-4 of 4 Reports Page 2 of 2" :
                "1-2 of 4 Reports Page 1 of 2 <a href='/reports_list?page=2'>&gt;</a>";
            data+="<h3>Generated reports:</h3><table><tr><th></th><th>Generation Time &#9660;</th>"
                  "<th>Title</th><th>Type</th><th>Subject</th><th>User</th><th>Report Start</th><th>Report End</th></tr>";
            auto row=[&](QByteArray id,QByteArray time,QByteArray link,QByteArray user) {
                data+="<tr><td><input type=checkbox value='"+id+"'></td><td>"+time+"</td><td>"+link+
                    "</td><td>Custom</td><td>Balcony</td><td>"+user+"</td><td>"+start+"</td><td>"+end+"</td></tr>";
            };
            if (!second) {
                row("401","Pending",title,"operator");
                row("402",stamp,"<a href='/wrong'>"+title+"</a>","teammate");
            } else {
                row("403",stamp,"<a href='https://other.invalid/report'>"+title+"</a>","other");
                row("404",stamp,"<a href='/catalog-detail'>"+title+"</a>","teammate");
            }
            data+="</table>";
        } else if (path=="/catalog-detail" && catalogTest && !submissions && !definitionOpened && ++details==1) {
            data+="<h2>"+title+" for Balcony</h2>"+start+" to "+end+
                "<br>Generated on "+stamp+"<br><a href='/pdf'>PDF export</a>";
        } else if (path=="/reports_list" && submissions==(existing?0:1)) {
            ++reads;
            data+="<h3>Generated reports:</h3><table><tr><th></th><th>Generation Time &#9660;</th>"
                "<th>Title<br><input placeholder='Search'></th><th>Type</th><th>Subject</th><th>User</th>"
                "<th>Report Start</th><th>Report End</th></tr>";
            auto row=[&](QByteArray id,QByteArray time,QByteArray link,QByteArray user) {
                data+="<tr><td><input type=checkbox value='"+id+"'></td><td>"+time+"</td><td>"+link+"</td><td>Custom</td><td>"+subject+
                    "</td><td>"+user+"</td><td>"+start+"</td><td>"+end+"</td></tr>";
            };
            const QByteArray wrong="<a href='/wrong'>"+title+"</a>";
            row("401",stamp,wrong,"other");
            row("402","01/01/2020 12:00 AM PST",wrong,"operator");
            if (!existing && reads>1) row("403",stamp,wrong,"operator");
            if (!url.hasQuery() || (!existing && reads<3)) row("404","Pending",title,"operator");
            else row("404",stamp,"<a href='/detail' target='_blank'>"+title+"</a>","operator");
            data+="</table>";
            if (single) data.replace("Generation Time &#9660;","Generated Time");
        } else if (path=="/detail" && reads>=(existing?1:3) && ++details<=(recover?2:1)) {
            data+="<h2>"+title+" for "+subject+"</h2>"+start+" to "+end+
                "<br>Generated on "+stamp+"<br><a href='/pdf' target='_blank'>PDF export</a>";
            if (single) data+="<a href='/pdf' title='PDF export'><span></span></a>";
        } else if (path=="/pdf" && details==downloads+1 && submissions==((existing||catalogTest)?0:1) &&
                   ++downloads<=(recover?2:1)) {
            if (recover && downloads==1) {
                data="<html>Export unavailable</html>";
                qInfo("Fixture rejected HTML instead of PDF");
                return;
            }
            headers=single ? "Content-Type: application/pdf\r\nContent-Disposition: inline" :
                "Content-Type: application/pdf\r\nContent-Disposition: attachment; filename=report.pdf";
            data.clear();
            QBuffer buffer(&data);
            buffer.open(QIODevice::WriteOnly);
            QPdfWriter writer(&buffer);
            QPainter painter(&writer);
            painter.drawText(100,500,"Offline attachment");
        } else {
            code=404;
        }
        if (path!="/favicon.ico") qInfo()<<"Fixture"<<method<<path<<code;
    }
};
