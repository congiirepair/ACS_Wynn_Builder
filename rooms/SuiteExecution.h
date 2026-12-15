#pragma once
#include "SuiteWorkflow.h"
#include <QElapsedTimer>

namespace Rooms {
// The same sequence is exercised by a scripted lab double. There is no retry
// after dispatch, even when the controller never acknowledges a command.
template<class Transport>
Result runVerified(Transport &shell,const Session &session,const Snapshot &reviewed,
                   const Request &request,Report progress) {
    QString stepLabel;
    auto stop=[&](QString message) {
        return Result{{},stepLabel+message+" Review controller state before retrying.",false};
    };

    const bool moving=request.action==Action::Move || request.action==Action::Restore;
    Snapshot expected=reviewed;
    if (!plan(reviewed,request).valid()) return stop("Review the selection.");
    const int steps=moving?int(request.selected.size()):1;
    for (int step=0;step<steps;++step) {
        Request one=request;
        if (moving) {
            one.selected={request.selected.at(step)};
            stepLabel=QString("%1 of %2 verified. Stopped at %3. ").arg(step).arg(steps).arg(one.selected.first());
        }
        progress(QString("Checking %1 of %2").arg(step+1).arg(steps));
        auto now=shell.read(session);
        if (!now.ready() && !shell.error.isEmpty()) return stop(shell.error);
        if (!unchanged(now,expected)) return stop("Inventory changed or incomplete.");
        const auto p=plan(now,one);
        if (!p.valid()) return stop(p.error);
        auto lines=commands(now,one,p);
        if (lines.isEmpty()) return stop("No valid operation.");
        // read() returns to the reviewed /md node. Never regroup under /mm.
        if (!shell.command("cd "+session.node,nullptr,session.node.section('/',-1))) return stop(shell.error);
        for (const auto &line:lines) {
            const bool localEdit=!moving && line!="configure terminal" && line!="write memory";
            if (!shell.command(line,nullptr,session.node.section('/',-1),localEdit)) return stop(shell.error);
        }
        simulate(expected,one,p);
        QElapsedTimer timer; timer.start();
        bool verified=false;
        int online=0;
        do {
            if (moving) {
                progress("Waiting for "+one.selected.first()+" to return online in its destination group.");
                shell.pause();
            }
            auto check=moving?shell.poll(session,expected):shell.read(session);
            if (!check.ready()) return stop(shell.error);
            if (unchanged(check,expected) && (!moving || check.aps.value(one.selected.first()).up)) {
                if (!moving || ++online>=2) {
                    if (moving) {
                        check=shell.read(session);
                        if (!unchanged(check,expected) || !check.aps.value(one.selected.first()).up)
                            return stop("Destination or WLAN verification failed.");
                    }
                    expected=check; verified=true; break;
                }
            }
            else online=0;
            if (!moving || (!unchanged(now,check) && !unchanged(check,expected))) break;
        } while (timer.elapsed()<300000 && !shell.interrupted());
        if (!verified) return stop("Post-change verification failed.");
    }
    return {expected,"Verified the AP assignments and WLAN associations on the controller.",true};
}
}
