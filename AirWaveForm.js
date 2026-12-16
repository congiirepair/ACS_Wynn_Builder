// Called once per operation, only in the Stations top-level document.
// Only the explicit sign-in command carries credentials. Return no login values.
(request, offline) => {
    "use strict";
    const state = (page, more = {}) => ({page, ...more});
    const stop = reason => state("manual", {reason});
    if (window !== top || (offline ? location.href !== "about:blank" :
        location.origin !== "https://airwave.coxhn.net")) return stop("site");
    const all = (selector, root = document) => Array.from(root.querySelectorAll(selector));
    const shown = el => !!el?.getClientRects().length && getComputedStyle(el).visibility !== "hidden";
    const single = list => list.length === 1 ? list[0] : null;
    const text = el => (el?.innerText || el?.textContent || "").replace(/\s+/g, " ").trim();
    const name = el => ((el.matches("input") ? el.value : text(el)) || el.getAttribute("aria-label") || el.title).trim();
    if (!document.body) return state("loading");
    const passwords = all("input[type=password]").filter(shown);
    const password = single(passwords);
    if (passwords.length>1) return stop("signin");
    if (request.command === "signin") {
        const form = password?.form;
        if (!form || form.method.toLowerCase() !== "post" || !request.user || !request.secret)
            return stop("signin");
        const user = single(all('input:not([type]),input[type=text],input[type=email]', form)
            .filter(el => shown(el) && !el.disabled && !el.readOnly));
        const login = single(all('button,input[type=submit],input[type=button]', form)
            .filter(el => shown(el) && !el.disabled && /^log\s*in$/i.test(name(el))));
        const trusted = () => [form.action,login?.formAction || form.action].every(raw => {
            const url=new URL(raw,location.href);
            return !url.username && !url.password && url.origin === location.origin &&
                (offline || url.protocol==="https:");
        });
        if (!user || !login || login.form!==form || !trusted() ||
            (login.formMethod && login.formMethod.toLowerCase()!=="post")) return stop("signin");
        for (const [field,value] of [[user,request.user],[password,request.secret]]) {
            field.value=value;
            field.dispatchEvent(new Event("input",{bubbles:true}));
            field.dispatchEvent(new Event("change",{bubbles:true}));
        }
        if (!form.isConnected || !trusted() || form.method.toLowerCase()!=="post" ||
            (login.formMethod && login.formMethod.toLowerCase()!=="post") || login.form!==form) return stop("signin");
        login.click();
        return state("signingIn");
    }
    if (password) return state("login");
    const links = all("a,button,[role=button],[role=menuitem],input[type=submit],input[type=button]")
        .filter(el => shown(el) && !el.disabled);
    const button = label => single(links.filter(el => name(el) === label));
    // Some AMP menus are rendered as clickable tree labels, without an anchor.
    const menu = label => button(label) || single(all("li,span,div").filter(el =>
        el.childElementCount === 0 && shown(el) && text(el) === label &&
        (el.onclick || getComputedStyle(el).cursor === "pointer" || el.closest("nav,[role=navigation]"))));
    const words = document.body.innerText;
    const command = request.command;
    const watching = command === "watch" || command === "refresh" || command === "export";
    const pdf = button("PDF export");
    const normalize = s => (s || "").replace(/\s+/g," ").trim();
    const dates = s => Array.from(s.matchAll(/\b(\d{1,2})\/(\d{1,2})\/(\d{4})\s+(\d{1,2}):(\d\d)\s*(AM|PM)?\s*(PST|PDT)?/gi),
        ([,m,d,y,h,min,period,zone]) => {
            const hour = period ? +h%12 + (period.toUpperCase()==="PM" ? 12 : 0) : +h;
            const day = [m,d,y].map(n=>n.padStart(2,"0")).join("/");
            const wall = day+" "+String(hour).padStart(2,"0")+":"+min;
            const utc = zone ? Date.UTC(+y,+m-1,+d,hour+(zone.toUpperCase()==="PST"?8:7),+min) : 0;
            return {wall,utc};
        });
    const recent = stamp => stamp && stamp.utc && stamp.utc >= request.since && stamp.utc <= Date.now()+60000;
    const interval = stamps => stamps.length>=2 && stamps[0].wall===request.start && stamps[1].wall===request.end;
    if (pdf && /Generated on/i.test(words)) {
        if (!watching) return state("detail");
        const parts = normalize(words).split(/Generated on/i);
        const title = normalize(request.title);
        if (!title || parts.length!==2 || !parts[0].includes(title) ||
            !interval(dates(parts[0]).slice(-2)) || !recent(dates(parts[1])[0])) return stop("different");
        if (command!=="export") return state("matched");
        // Ask WebView2 to download the official PDF even for an inline link.
        if (pdf.matches("a[href]") && !offline && !pdf.href.startsWith("javascript:")) {
            if (new URL(pdf.href).origin!==location.origin) return stop("different");
            pdf.removeAttribute("target");
            pdf.download="AirWave.pdf";
        }
        pdf.click();
        return state("exporting");
    }
    if (command==="export") return stop("different");
    const preparing = command === "prepare";
    const generated = /Generated reports\s*:/i.test(words) && /GENERATION TIME/i.test(words);
    const definitionsPage = /Report definitions\s*:/i.test(words) && /New Report Definition/i.test(words);
    const form = button("Add and Run") && /Report Definition/i.test(words);
    // The SSID is also the title. Require a fresh Custom run by this operator
    // with the same subject and interval. Never guess between duplicate rows.
    // Refresh the list with a GET. Reloading the submission could repeat a POST.
    if (watching) {
        if (!request.title || !request.start || !request.end || !request.since || !request.ssids?.length)
            return stop("different");
        if (generated) {
            const header=all("tr").find(r => Array.from(r.cells).some(c=>/^generation time$/i.test(text(c))) &&
                Array.from(r.cells).some(c=>/^report start$/i.test(text(c))));
            if (!header) return stop("list");
            const cols=Array.from(header.cells).map(cell=>text(cell).toLowerCase());
            const cell=(row,key)=>row.cells[cols.findIndex(c=>c===key || c.startsWith(key+" "))];
            const operator = normalize(words).match(/\bLog out\s+(\S+)/i)?.[1];
            if (!operator) return stop("list");
            const rows = all("tr").filter(row => {
                if (!shown(row) || text(cell(row,"title"))!==normalize(request.title) ||
                    text(cell(row,"type"))!=="Custom") return false;
                const owner=text(cell(row,"user"));
                if (owner!==operator) return false;
                const subject=text(cell(row,"subject"));
                if (request.ssids.length===1 ? subject!=="SSID "+normalize(request.ssids[0]) :
                    !/^\(Multiple(?:\.{3}|…)?\)$/i.test(subject) &&
                    subject!=="SSIDs "+normalize(request.title) && subject!=="SSID "+normalize(request.title)) return false;
                const stamp=text(cell(row,"generation time"));
                return interval(dates(text(cell(row,"report start"))+" "+text(cell(row,"report end")))) &&
                    (/^(pending|running|queued|processing)/i.test(stamp) || recent(dates(stamp)[0]));
            });
            if (rows.length>1) return stop("different");
            const row=rows[0];
            if (row && recent(dates(text(cell(row,"generation time")))[0])) {
                const link = single(all("a",row).filter(a => shown(a) && text(a) === normalize(request.title)));
                if (!link || !link.href || (!offline && new URL(link.href).origin !== location.origin))
                    return stop("different");
                link.click();
                return state("opening");
            }
        }
        if ((generated || definitionsPage) && command === "refresh") {
            const list = button("Generated") || button("Generated Reports");
            if (offline) { if (list) list.click(); }
            else {
                if (location.pathname !== "/reports_list" && (!list?.href ||
                    new URL(list.href).origin !== location.origin ||
                    new URL(list.href).pathname !== "/reports_list")) return stop("list");
                location.assign(location.origin + "/reports_list");
            }
        }
        if (form && command === "refresh") return stop("unsure");
        return state("waiting");
    }
    if ((command === "fill" || command === "submit") && !form) return stop("changed");
    const follow = (el, step) => {
        if (!el) return stop("navigation");
        if (request.previous === step) return state("advance",{step});
        el.click();
        return state("advance", {step});
    };
    if (generated && !preparing) {
        const row = request.title && single(all("tr").filter(r =>
            all("td",r).some(cell => text(cell) === request.title)));
        return state(row && /\bPending\b/i.test(text(row)) ? "pending" : "generated");
    }
    if (definitionsPage) {
        return preparing ? follow(button("Add") || button("New Report Definition"),"add") : state("definitions");
    }
    if (!form) {
        const reports = menu("Reports");
        const definitions = menu("Definitions") || menu("Report Definitions");
        if (!reports && !definitions) return state("loading");
        if (!preparing) return state("home");
        if (definitions && /Reports/i.test(words)) return follow(definitions,"definitions");
        return follow(reports,"reports");
    }
    if (command === "inspect") return state("form");

    // Match a label and its own controls, never a field by its screen position.
    const clean = s => s.replace(/:$/, "").trim();
    const labels = all("td,th,label,legend,span,div,dt,b,strong").filter(el =>
        el.childElementCount < 4 && el.textContent.length < 100 && shown(el));
    function field(pattern, selector) {
        for (const label of labels.filter(el => pattern.test(clean(text(el))))) {
            if (label.control?.matches(selector)) return label.control;
            for (let row = label; row && row !== document.body; row = row.parentElement) {
                const items = all(selector,row).filter(shown);
                if (items.length) return single(items);
                if (row.matches("tr,fieldset,form")) break;
            }
        }
        return null;
    }
    const input = 'input:not([type]),input[type=text],input[type=search]';
    const title = field(/^Title$/,input);
    const type = field(/^Type$/,"select");
    if (!title || !type || text(type.selectedOptions[0]) !== "Custom" || !words.includes("Custom Options"))
        return stop("custom");
    const action = button("Add and Run");
    if (title.form && (title.form !== (action.form || action.closest("form")) ||
        new URL(action.getAttribute("formaction") || title.form.action || location.href,
            location.href).origin !== location.origin)) return stop("custom");
    if ((preparing || command === "fill") && title.value.trim()) return stop("existing");

    // Restrict drag targets to the box headed Selected Options.
    function selectedBox() {
        const heading = labels.find(el => text(el) === "Selected Options");
        if (!heading) return null;
        const cell = heading.closest("th,td");
        const column = cell?.parentElement.nextElementSibling?.cells?.[cell.cellIndex];
        const box = column || heading.nextElementSibling || cell?.querySelector("ul,ol,[role=list]") ||
            heading.parentElement.nextElementSibling;
        if (!box || text(box).includes("Available Options") || text(box).includes("Report Restrictions"))
            return null;
        return all("ul,div,ol,td,[role=list]",box).find(el => shown(el) &&
            el.clientHeight >= 80 && el.clientWidth >= 120) || box;
    }
    const box = selectedBox();
    if (!box) return stop("widgets");
    const widgets = ["Client Count","Usage by SSID"];
    const selected = text(box).replace(/Network Usage\s*:\s*/g,"Network Usage: ");
    let extra = selected;
    for (const widget of widgets) extra = extra.replace("Network Usage: " + widget,"").trim();
    if (extra) return stop("widgets");

    function drag(item) {
        // Let AirWave's own handlers create the widget and its dependent controls.
        // Older AirWave versions can use mouse-based drag rather than HTML5.
        box.scrollIntoView({block:"center"});
        const center = el => {
            const r = el.getBoundingClientRect();
            return {clientX:r.left+r.width/2,clientY:r.top+r.height/2,bubbles:true,cancelable:true,view:window};
        };
        const from = center(item), to = center(box);
        if (item.draggable || item.closest('[draggable=true]')) {
            const dataTransfer = new DataTransfer();
            const send = (el,event,pos) => el.dispatchEvent(new DragEvent(event,{...pos,dataTransfer}));
            send(item,"dragstart",from);
            send(box,"dragenter",to);
            send(box,"dragover",to);
            send(box,"drop",to);
            send(item,"dragend",to);
        } else {
            const mouse = (el,event,pos) => el.dispatchEvent(new MouseEvent(event,
                {...pos,buttons:event === "mouseup" ? 0 : 1,button:0}));
            mouse(item,"mousedown",from);
            mouse(item,"mousemove",{...from,clientX:from.clientX+12});
            mouse(box,"mousemove",to);
            mouse(box,"mouseup",to);
        }
    }
    for (const widget of widgets) {
        if (selected.includes("Network Usage: " + widget)) continue;
        if (!preparing) return stop("widgets");
        const item = single(all("a,span,li,div,td,[draggable=true]").filter(el =>
            el.childElementCount === 0 && text(el) === widget && shown(el) && !box.contains(el)));
        if (!item) {
            const heading = labels.find(el => text(el) === "Network Usage" && !box.contains(el));
            const expand = heading?.querySelector('img,[aria-expanded=false]') ||
                heading?.previousElementSibling?.closest('img,[aria-expanded=false]') ||
                heading?.closest("li,tr")?.querySelector('[aria-expanded=false],img[alt="+"]') ||
                (heading && single(all("img",heading.parentElement))) ||
                (heading && getComputedStyle(heading).cursor==="pointer" ? heading : null);
            if (expand && request.previous !== "expand") return follow(expand,"expand");
            return stop("widgets");
        }
        if (request.previous === widget) return stop("widgets");
        drag(item);
        return state("advance",{step:widget});
    }
    const ssidLabel = /^(?:Filter by |Limit to |Restrict to )?SSIDs?(?: Filter| Restriction)?$/i;
    const choice = value => clean(value).replace(/^[- ]+|[- ]+$/g,"").replace(/ SSIDs?$/i,"").toLowerCase();
    const caption = el => {
        const label = el.labels?.[0];
        if (label) return label.textContent.trim();
        if (el.nextSibling?.nodeType === Node.TEXT_NODE && el.nextSibling.textContent.trim())
            return el.nextSibling.textContent.trim();
        const sibling = el.nextElementSibling;
        return sibling?.matches("span,label") ? sibling.textContent.trim() : "";
    };
    const notify = el => {
        for (const event of ["input","change"]) el.dispatchEvent(new Event(event,{bubbles:true}));
    };
    const filter = field(ssidLabel,"select");
    let filterRow;
    if (filter) {
        filterRow = filter.closest("tr,fieldset") || filter.parentElement;
        const option = single(Array.from(filter.options).filter(o => choice(text(o)) === "selected"));
        if (!option || option.disabled || filter.disabled) return stop("filter");
        if (!option.selected) {
            if (!preparing || request.previous === "filter") return stop("filter");
            option.selected = true;
            notify(filter);
            return state("advance",{step:"filter"});
        }
    } else {
        const radio = single(all("input[type=radio]").filter(el => shown(el) &&
            choice(caption(el)) === "selected" &&
            /ssid/i.test(el.name + " " + text(el.closest("tr,fieldset")?.firstElementChild))));
        if (!radio || radio.disabled) return stop("filter");
        filterRow = radio.closest("tr,fieldset") || radio.parentElement;
        if (!radio.checked) {
            if (!preparing || request.previous === "filter") return stop("filter");
            return follow(radio,"filter");
        }
    }

    const usage = labels.find(el => text(el) === "Usage by SSID:" && !box.contains(el));
    const before = (a,b) => !!(a.compareDocumentPosition(b) & Node.DOCUMENT_POSITION_FOLLOWING);
    if (!usage || !before(filterRow,usage)) return stop("ssids");
    const boxes = all("input[type=checkbox]").filter(el => before(filterRow,el) && before(el,usage));
    const ssids = boxes.map(caption);
    if (!ssids.length || boxes.some(el => el.disabled || !shown(el)) ||
        new Set(ssids).size !== ssids.length || ssids.some(s => !s || /^(?:select all|all ssids)$/i.test(s)))
        return stop("ssids");
    const start = field(/^Report Start$/,input), end = field(/^Report End$/,input);
    if (!start || !end || new Set([start,end,title]).size !== 3 ||
        [start,end,title].some(el => el.readOnly || el.disabled)) return stop("dates");
    if (preparing) return state("choose",{ssids});
    if (!["fill","submit"].includes(command)) return stop("form");

    const wanted = new Set(request.ssids);
    if (!wanted.size || wanted.size !== request.ssids.length || !request.title?.trim() || !request.start || !request.end ||
        request.ssids.some(s => !ssids.includes(s))) return stop("changed");
    if (command === "fill") {
        for (const [i,el] of boxes.entries()) {
            if (!el.isConnected) return stop("changed");
            if (el.checked !== wanted.has(ssids[i])) el.click();
        }
        for (const [el,value] of [[title,request.title],[start,request.start],[end,request.end]]) {
            if (!el.isConnected) return stop("changed");
            el.value = value;
            notify(el);
        }
        return state("advance",{step:"verify"});
    }
    if (boxes.some((el,i) => el.checked !== wanted.has(ssids[i]) || el.form !== title.form) ||
        start.form !== title.form || end.form !== title.form ||
        title.value !== request.title || start.value !== request.start || end.value !== request.end)
        return stop("changed");
    // Only an explicit Generate Report from the native picker reaches this command.
    // Recheck the three independent one-time settings immediately before click.
    if (request.title !== request.ssids.join(", ")) return stop("changed");
    for (const label of ["Schedule","Email Report","Export Report"]) {
        const radio = field(new RegExp("^"+label+"$","i"),"input[type=radio]:checked");
        if (!radio || !shown(radio) || !/^no$/i.test(caption(radio))) return stop("delivery");
    }
    if (action.dataset.acsSubmitted || action.getAttribute("aria-disabled")==="true")
        return stop("changed");
    action.dataset.acsSubmitted = "true";
    action.click();
    return state("waiting");
}
