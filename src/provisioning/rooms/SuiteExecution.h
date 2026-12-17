#pragma once
#include "SuiteWorkflow.h"
#include <QElapsedTimer>

namespace Rooms {
// The same sequence is exercised by a scripted lab double. There is no retry
// after dispatch, even when the controller never acknowledges a command.
template <class Transport>
Result runVerified(Transport &shell, const Session &session, const Snapshot &reviewed,
                   const Request &request, Report progress) {
    QString stepLabel;
    auto stop = [&](QString message) {
        return Result{{}, stepLabel + message + " Review controller state before retrying.", false};
    };

    const auto reviewedPlan = plan(reviewed, request);
    if (!reviewedPlan.valid())
        return stop(reviewedPlan.error);
    const bool cleanup = request.action == Action::Cleanup;
    if (cleanup && !request.cleanupConfirmed)
        return stop("Confirm ACS ownership and the original AP group.");
    const bool deploy = request.action == Action::Deploy;
    const bool detach = request.action == Action::DirectDetach;
    if (deploy && !request.rebootConfirmed)
        return stop("Confirm the checked APs and reboot impact.");
    if (detach && !request.ownershipConfirmed)
        return stop("Confirm ACS owns this WLAN.");
    const auto actions = (cleanup || deploy) ? reviewedPlan.steps : QList<Request>{request};
    if (actions.isEmpty())
        return stop("No verified steps.");
    QList<Request> steps;
    QStringList orderAPs;
    for (const auto &action : actions) {
        if (action.action == Action::Move || action.action == Action::Restore) {
            for (const auto &name : action.selected) {
                auto one = action;
                one.selected = {name};
                steps.append(one);
                if (cleanup || deploy)
                    orderAPs << name;
            }
        } else
            steps.append(action);
    }
    auto allOnline = [&](const Snapshot &snapshot) {
        for (const auto &name : orderAPs)
            if (!snapshot.aps.value(name).up)
                return false;
        return true;
    };
    QSet<QString> remaining;
    for (const auto &step : actions)
        if (cleanup && step.action == Action::Remove)
            remaining.insert(step.profile);
    if (detach)
        remaining.insert(request.profile);
    Snapshot expected = reviewed;
    for (int step = 0; step < steps.size(); ++step) {
        const auto &one = steps.at(step);
        const bool moving = one.action == Action::Move || one.action == Action::Restore;
        const auto item = moving                          ? one.selected.first()
                          : one.action == Action::Prepare ? reviewedPlan.group
                          : one.action == Action::Delete  ? one.source
                                                          : one.profile;
        if (moving || cleanup || deploy)
            stepLabel = QString("%1 of %2 verified. Stopped at %3. ").arg(step).arg(steps.size()).arg(item);
        progress(QString("Checking %1 of %2").arg(step + 1).arg(steps.size()));
        auto now = shell.read(session);
        if (!now.ready() && !shell.error.isEmpty())
            return stop(shell.error);
        if (!unchanged(now, expected))
            return stop("Inventory changed or incomplete.");
        if (!allOnline(now))
            return stop("An AP in this order is offline.");
        if (detach || (cleanup && (step == 0 || !moving))) {
            progress("Verifying group and WLAN references across Towers.");
            if (!shell.exclusive(session, reviewedPlan.group, remaining))
                return stop(shell.error);
            // Inventory can drift during the device reads. Recheck just before writing.
            now = shell.read(session);
            if (!unchanged(now, expected) || !allOnline(now))
                return stop("Inventory changed during the ownership check.");
        }
        const auto p = plan(now, one);
        if (!p.valid())
            return stop(p.error);
        auto lines = commands(now, one, p);
        if (lines.isEmpty())
            return stop("No valid operation.");
        const bool purge = cleanup && one.action == Action::Remove;
        if (purge) {
            if (!remaining.contains(one.profile) ||
                ownerOf(now, one.source, one.profile) != request.customer ||
                !lines.endsWith("write memory") || lines.value(lines.size() - 2) != "end")
                return stop("Customer WLAN ownership could not be verified.");
            const auto quoted = " \"" + one.profile + "\"";
            int at = lines.size() - 2;
            for (const auto &kind : {"wlan virtual-ap", "wlan ssid-profile", "wlan ht-ssid-profile",
                                     "aaa profile", "aaa authentication dot1x"})
                lines.insert(at++, QString("no ") + kind + quoted);
        }
        // read() returns to the reviewed /md node. Never regroup under /mm.
        if (!shell.command("cd " + session.node, nullptr, session.node.section('/', -1)))
            return stop(shell.error);
        for (const auto &line : lines) {
            const bool localEdit = !moving && line != "configure terminal" && line != "write memory";
            if (!shell.command(line, nullptr, session.node.section('/', -1), localEdit))
                return stop(shell.error);
        }
        simulate(expected, one, p);
        if (purge) {
            eraseProfiles(expected, one.profile);
            remaining.remove(one.profile);
        }
        QElapsedTimer timer;
        timer.start();
        bool verified = false;
        int online = 0;
        do {
            if (moving) {
                progress("Waiting for " + one.selected.first() +
                         " to return online in its destination group.");
                shell.pause();
            }
            auto check = moving ? shell.poll(session, expected) : shell.read(session);
            if (!check.ready())
                return stop(shell.error);
            if (unchanged(check, expected) && (!moving || check.aps.value(one.selected.first()).up)) {
                if (!moving || ++online >= 2) {
                    if (moving) {
                        check = shell.read(session);
                        if (!unchanged(check, expected) || !check.aps.value(one.selected.first()).up)
                            return stop("Destination or WLAN verification failed.");
                    }
                    if (!allOnline(check))
                        return stop("An AP in this order is offline.");
                    expected = check;
                    verified = true;
                    break;
                }
            } else
                online = 0;
            if (!moving || (!unchanged(now, check) && !unchanged(check, expected)))
                break;
        } while (timer.elapsed() < 300000 && !shell.interrupted());
        if (!verified)
            return stop("Post-change verification failed.");
    }
    return {expected, "Verified the AP assignments and WLAN associations on the controller.", true};
}
}
