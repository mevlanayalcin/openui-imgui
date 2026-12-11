// openui_imgui_app — demos.cpp
// Six OpenUI Lang 1.0 showcase programs. They are written the way a model would answer
// the matching prompt: positional props, one statement per line, state declared first,
// and every helper statement reachable from `root`.
#include "demos.hpp"

#include <string>
#include <vector>

namespace openui::app {
namespace {

const char* const kTokyo = R"OUI($day = "Saturday"
$travellers = [2]
$pace = "balanced"
$pinned = false

root = Stack([intro, controlsRow, dayTabs, closingRow], "column", "l", "stretch", "start", false)

intro = CardHeader("Tokyo weekend planner", "Two days, three neighbourhoods, zero wasted transfers")

controlsRow = Stack([dayField, paceField, partyField, pinField], "row", "l", "end", "start", true)
dayField = Stack([dayLabel, daySelect], "column", "xs", "stretch", "start", false)
dayLabel = Label("Day")
daySelect = Select("day", dayOptions, "Pick a day", null, $day, "medium")
dayOptions = [SelectItem("Saturday"), SelectItem("Sunday")]
paceField = Stack([paceLabel, paceGroup], "column", "xs", "stretch", "start", false)
paceLabel = Label("Pace")
paceGroup = RadioGroup("pace", paceItems, "balanced", null, $pace)
paceItems = [RadioItem("Relaxed", "Two stops, long lunches", "relaxed"), RadioItem("Balanced", "Four stops, two districts", "balanced"), RadioItem("Packed", "Six stops, train hops", "packed")]
partyField = Stack([partyLabel, partySlider], "column", "xs", "stretch", "start", false)
partyLabel = Label("Travellers")
partySlider = Slider("party", "discrete", 1, 6, 1, [2], null, null, $travellers)
pinField = Stack([pinLabel, pinButton], "column", "xs", "stretch", "start", false)
pinLabel = Label("Plan")
pinButton = Button($pinned ? "Plan pinned" : "Pin plan", Action([@Set($pinned, true), @ToAssistant("Pin the Tokyo weekend plan")]), "secondary")

dayTabs = Tabs([planTab, budgetTab, notesTab])
planTab = TabItem("plan", "Itinerary", [kpiRow, scheduleCard])
budgetTab = TabItem("budget", "Budget", [budgetCard])
notesTab = TabItem("notes", "Field notes", [notesCard])

kpiRow = Stack([kpiWalk, kpiWeather, kpiReserve], "row", "m", "stretch", "start", true)
kpiWalk = MetricIndicatorInline("24.6 km", "Walking over the weekend")
kpiWeather = MetricIndicatorInline("18° / 11°", $day == "Saturday" ? "Saturday · clear skies" : "Sunday · rain after 16:00")
kpiReserve = MetricIndicatorInline("¥6,200", "Reserve for food and gifts")

scheduleCard = Card([scheduleHead, daySummary, itinerary, paceCallout])
scheduleHead = CardHeader($day + " route", $day == "Saturday" ? "Shibuya → Daikanyama → Nakameguro" : "Yanaka → Ueno → Asakusa")
daySummary = TextContent($day == "Saturday" ? "Start early: Meiji Jingu is quiet before 09:00 and the Harajuku crossing only gets busier." : "Sunday is slower: Yanaka's shopping street opens at 10:00 and the temples stay open until dusk.", "small")
itinerary = $day == "Saturday" ? stepsSaturday : stepsSunday
stepsSaturday = Steps([sat1, sat2, sat3, sat4])
sat1 = StepsItem("09:00 · Meiji Jingu", "Walk the torii avenue, then coffee at Koffee Mameya in Omotesando.")
sat2 = StepsItem("11:30 · Daikanyama T-Site", "Bookstore browse, then a light lunch on the terrace.")
sat3 = StepsItem("14:00 · Nakameguro canal", "Canal walk and a vintage stop along the west bank.")
sat4 = StepsItem("19:30 · Sushi Saito", "Counter seats for two. Arrive ten minutes early, cash for the deposit.")
stepsSunday = Steps([sun1, sun2, sun3])
sun1 = StepsItem("10:00 · Yanaka Ginza", "Cat-town shopping street, then taiyaki from the corner stall.")
sun2 = StepsItem("12:30 · Ueno Park", "Museums and the lotus pond; skip the zoo on weekends.")
sun3 = StepsItem("16:00 · Asakusa", "Senso-ji at golden hour, dinner on Hoppy Street.")
paceCallout = Callout("info", "Pace set to " + $pace, $pace == "relaxed" ? "We drop two stops and keep one long lunch." : ($pace == "packed" ? "We keep all six stops and add a train hop to Shimokitazawa." : "Four stops with a real sit-down lunch."), null)

budgetCard = Card([budgetHead, budgetTable, budgetTotal, budgetSplit])
budgetHead = CardHeader("Weekend budget", "Estimates for two travellers, tax included")
budgetLabels = ["Ryokan (1 night)", "Trains and metro", "Food and coffee", "Museums", "Gifts"]
budgetPlanned = [34000, 4200, 28000, 3000, 8000]
budgetActual = [34000, 3860, 24500, 3000, 0]
budgetStatus = ["Booked", "Suica loaded", "In progress", "Tickets held", "Not started"]
budgetTable = Table([Col("Line item", budgetLabels), Col("Planned ¥", budgetPlanned, "number"), Col("Actual ¥", budgetActual, "number"), Col("Status", budgetStatus)])
budgetTotal = MetricIndicatorInline("¥70,360", "Committed so far", trendUp)
budgetSplit = EntityList(splitRows, "default", splitHeader, splitFooter)
splitRows = [{ left: "Booked", right: "¥61,360", rightVariant: "number" }, { left: "Still open", right: "¥8,860", rightVariant: "number" }]
splitHeader = { left: "Budget tracker", right: $day }
splitFooter = { left: "Total planned", right: "¥70,220", rightVariant: "number" }
trendUp = { direction: "up", value: 6.4 }

notesCard = Card([notesHead, noteList, noteCode])
notesHead = CardHeader("Field notes", "Small things that save an hour")
noteList = ListBlock([note1, note2, note3], "number", "default")
note1 = ListItem("Load a Suica card before landing", "Add it to your wallet and top up ¥3,000", null, "Open guide", @OpenUrl("https://www.jreast.co.jp/e/pass/suica.html"))
note2 = ListItem("Reserve the Ghibli Museum ten days out", "Tickets release at 10:00 JST", null, "Open site", @OpenUrl("https://www.ghibli-museum.jp/en/"))
note3 = ListItem("Carry cash for small counters", "Many kissaten are cash only", null, "Copy checklist", @ToAssistant("Create a Tokyo packing checklist"))
noteCode = CodeBlock("text", "Saturday\n09:00 Meiji Jingu\n11:30 Daikanyama T-Site\n14:00 Nakameguro canal\n19:30 Sushi Saito")

closingRow = Stack([bookButton, swapButton, budgetNote], "row", "m", "center", "start", true)
bookButton = Button("Book this itinerary", @ToAssistant("Book the Tokyo weekend itinerary for two travellers"), "primary")
swapButton = Button("Ask for a swap", @ToAssistant("Swap the Sunday afternoon for something indoors"), "secondary")
budgetNote = Text("text", "Prices in JPY · updated 12 minutes ago", null, "text", "sm")
)OUI";

const char* const kSaas = R"OUI($quarter = "Q4 FY26"
$region = "Global"

root = Stack([header, filterRow, kpiRow, chartsRowOne, chartsRowTwo, signalsRow], "column", "m", "stretch", "start", false)

header = CardHeader("Revenue and burn analytics", "ARR, retention and runway by quarter and region")

filterRow = Stack([quarterField, regionField, segmentField, resetField], "row", "l", "end", "start", true)
quarterField = Stack([quarterLabel, quarterSelect], "column", "xs", "stretch", "start", false)
quarterLabel = Label("Quarter")
quarterSelect = Select("quarter", quarterOptions, "Quarter", null, $quarter, "medium")
quarterOptions = [SelectItem("Q3 FY26"), SelectItem("Q4 FY26")]
regionField = Stack([regionLabel, regionSelect], "column", "xs", "stretch", "start", false)
regionLabel = Label("Region")
regionSelect = Select("region", regionOptions, "Region", null, $region, "medium")
regionOptions = [SelectItem("Global"), SelectItem("EMEA"), SelectItem("APAC")]
segmentField = Stack([segmentLabel, segmentChips], "column", "xs", "stretch", "start", false)
segmentLabel = Label("Segments")
segmentChips = Chips("segments", "multiple", segmentItems, null, ["enterprise"])
segmentItems = [ChipItem("enterprise", "Enterprise", null, false), ChipItem("midmarket", "Mid-market", null, false), ChipItem("selfserve", "Self-serve", null, false), ChipItem("partner", "Partner", null, false)]
resetField = Stack([resetLabel, resetButton], "column", "xs", "stretch", "start", false)
resetLabel = Label("Filters")
resetButton = Button("Reset", Action([@Reset($quarter), @Reset($region)]), "tertiary")

regionRevenue = $region == "EMEA" ? "€3.94M" : ($region == "APAC" ? "¥612M" : "$8.42M")
regionBurn = $region == "EMEA" ? "€1.12M" : ($region == "APAC" ? "¥168M" : "$1.94M")
regionGrowth = $region == "EMEA" ? 14.2 : ($region == "APAC" ? 21.6 : 18.4)
regionNote = $region == "EMEA" ? "EMEA added 41 logos this quarter" : ($region == "APAC" ? "APAC self-serve activation is up 31%" : "Enterprise expansion carries global net new ARR")

kpiRow = Stack([kpiRevenue, kpiNrr, kpiBurn, kpiRunway], "row", "m", "stretch", "start", true)
kpiRevenue = MetricIndicatorInline(regionRevenue, "Net new ARR · " + $quarter + " · +" + regionGrowth + "%", trendUp)
kpiNrr = MetricIndicatorInline("118.4%", "Net revenue retention")
kpiBurn = MetricIndicatorInline(regionBurn, "Monthly operating burn")
kpiRunway = MetricIndicatorInline("27 months", "Runway at current burn", trendUp)

quarterLabels = ["Q1", "Q2", "Q3", "Q4"]
globalRevenue = [4.2, 5.1, 6.3, 8.4]
emeaRevenue = [1.8, 2.2, 3.1, 3.9]
apacRevenue = [2.1, 2.6, 3.4, 4.6]
globalPlan = [4.0, 4.8, 5.9, 7.6]
emeaPlan = [1.6, 2.0, 2.8, 3.5]
apacPlan = [1.9, 2.4, 3.0, 4.1]
selectedRevenue = $region == "EMEA" ? emeaRevenue : ($region == "APAC" ? apacRevenue : globalRevenue)
selectedPlan = $region == "EMEA" ? emeaPlan : ($region == "APAC" ? apacPlan : globalPlan)

chartsRowOne = Stack([barCard, lineCard], "row", "m", "stretch", "start", true)
barCard = Card([barHead, barChart])
barHead = CardHeader("Revenue vs plan", $region + " · " + $quarter)
barChart = BarChart(quarterLabels, [Series("Revenue", selectedRevenue), Series("Plan", selectedPlan)], "grouped", "Quarter", "USD (m)", 140)
lineCard = Card([lineHead, lineChart])
lineHead = CardHeader("ARR by month", "Trailing twelve months")
monthLabels = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"]
globalArr = [18.2, 18.9, 19.6, 20.4, 21.3, 22.1, 23.0, 24.2, 25.6, 27.1, 28.8, 30.4]
emeaArr = [6.1, 6.4, 6.8, 7.1, 7.4, 7.8, 8.2, 8.7, 9.1, 9.6, 10.1, 10.8]
apacArr = [5.4, 5.7, 6.0, 6.3, 6.7, 7.0, 7.4, 7.9, 8.3, 8.8, 9.4, 10.0]
selectedArr = $region == "EMEA" ? emeaArr : ($region == "APAC" ? apacArr : globalArr)
lineChart = LineChart(monthLabels, [Series("ARR", selectedArr)], "natural", "Month", "USD (m)", 140)

chartsRowTwo = Stack([areaCard, pieCard], "row", "m", "stretch", "start", true)
areaCard = Card([areaHead, areaChart])
areaHead = CardHeader("Burn", "Operating cash out")
globalBurn = [1.42, 1.48, 1.55, 1.61, 1.68, 1.74, 1.79, 1.83, 1.88, 1.91, 1.94, 1.98]
emeaBurn = [0.82, 0.85, 0.88, 0.91, 0.94, 0.97, 1.00, 1.03, 1.06, 1.09, 1.12, 1.15]
apacBurn = [0.61, 0.64, 0.67, 0.70, 0.73, 0.76, 0.80, 0.84, 0.88, 0.92, 0.96, 1.01]
selectedBurn = $region == "EMEA" ? emeaBurn : ($region == "APAC" ? apacBurn : globalBurn)
areaChart = AreaChart(monthLabels, [Series("Burn", selectedBurn)], "linear", "Month", "USD (m)", 140)
pieCard = Card([pieHead, pieChart])
pieHead = CardHeader("Spend mix", "Q4 FY26 operating spend")
pieChart = PieChart(["R&D", "Sales", "G&A", "COGS"], [42, 26, 12, 20], "donut", "circular")

signalsRow = Stack([perfCard, insightCard], "row", "m", "stretch", "start", true)
perfCard = Card([perfHead, perfTable])
perfHead = CardHeader("Segment performance", "Net new ARR and CAC payback")
segmentNames = ["Enterprise", "Mid-market", "Self-serve", "Partner"]
segmentArr = [5.2, 1.8, 0.9, 0.5]
segmentPayback = [16, 11, 6, 19]
perfTable = Table([Col("Segment", segmentNames), Col("Net new ARR (m)", segmentArr, "number"), Col("Payback (months)", segmentPayback, "number")])
insightCard = Card([insightHead, insightCallout, insightList])
insightHead = CardHeader("Signals", "What changed this quarter")
insightCallout = Callout("info", $region + " pace", regionNote, null)
insightList = ListBlock([ins1, ins2], "number", "default")
ins1 = ListItem("Enterprise NRR 118.4%", "Expansion outpaces churn for a third quarter", null, "Ask for detail", @ToAssistant("Break down enterprise NRR by product line"))
ins2 = ListItem("CAC payback 14 months", "Two months better than plan", null, "Model a scenario", @ToAssistant("Model a CAC payback scenario at 12 months"))
trendUp = { direction: "up", value: 18.4 }
)OUI";

const char* const kIncident = R"OUI($acknowledged = false
$mitigated = false

root = Stack([header, banner, actionRow, impactCard, servicesCard, handoverCard], "column", "l", "stretch", "start", false)

header = InlineHeader("Incident war-room", "INC-4821 · Checkout latency · opened 14:02 UTC")

banner = Callout($mitigated ? "success" : "error", $mitigated ? "Mitigated" : "Active SEV-1", $mitigated ? "Error budget recovering; monitoring for 30 minutes before closure." : "p99 checkout latency 4.2s across EU-West. 3.1% of checkouts failing.", null)

actionRow = Stack([ackCard, mitigateCard, statusCard], "row", "m", "stretch", "start", true)
ackCard = Card([ackHead, ackMetric, ackButton])
ackHead = CardHeader("Acknowledge", "Page the on-call commander")
ackMetric = MetricIndicatorInline($acknowledged ? "Acknowledged" : "Unacknowledged", "14:02 UTC · page 1 of 2")
ackButton = Button($acknowledged ? "Acknowledged" : "Acknowledge incident", Action([@Set($acknowledged, true), @ToAssistant("Acknowledged INC-4821 as incident commander")]), "primary")
mitigateCard = Card([mitHead, mitMetric, mitButton])
mitHead = CardHeader("Mitigate", "Roll checkout-api back to v2.19.3")
mitMetric = MetricIndicatorInline($mitigated ? "Rollback shipped" : "Rollback staged", "EU-West deploy window open")
mitButton = Button("Mark mitigated", Action([@Set($mitigated, true), @ToAssistant("INC-4821 mitigated after checkout-api rollback")]), "secondary")
statusCard = Card([statusHead, statusSteps])
statusHead = CardHeader("Status", "Customer-visible timeline")
statusSteps = Steps([st1, st2, st3])
st1 = StepsItem("14:02 · Detected", "Alert: p99 latency above 3s for five minutes.")
st2 = StepsItem("14:09 · Triaged", "Suspect checkout-api v2.19.4 and its tax recalculation.")
st3 = StepsItem("14:16 · Mitigating", "Rollback to v2.19.3 in progress across EU-West.")

impactCard = Card([impactHead, impactTable, impactNote])
impactHead = CardHeader("Impact by service", "Error rate and p99 latency, last 15 minutes")
serviceNames = ["checkout-api", "payments", "cart", "search", "notifications"]
serviceErrors = [3.1, 0.4, 0.2, 0.0, 0.0]
serviceLatency = [4200, 610, 240, 180, 95]
impactTable = Table([Col("Service", serviceNames), Col("Error rate %", serviceErrors, "number"), Col("p99 (ms)", serviceLatency, "number")])
impactNote = Text("text", "checkout-api owns 84% of the error budget burn", null, "text", "sm")

servicesCard = Card([servicesHead, servicesTable])
servicesHead = CardHeader("Service owners", "Edit the status column, then publish")
editColumns = [{ type: "text", key: "service", header: "Service" }, { type: "select", key: "status", header: "Status", options: [{ value: "healthy", label: "Healthy" }, { value: "degraded", label: "Degraded" }, { value: "down", label: "Down" }] }, { type: "text", key: "owner", header: "Owner" }]
editRows = [{ id: "s1", values: ["checkout-api", "degraded", "payments-core"] }, { id: "s2", values: ["payments", "healthy", "payments-core"] }, { id: "s3", values: ["cart", "healthy", "storefront"] }, { id: "s4", values: ["search", "healthy", "discovery"] }]
servicesTable = EditableTable("services", editColumns, editRows)

handoverCard = Card([handoverHead, handoverForm, handoverNote])
handoverHead = CardHeader("Shift handover", "Validated locally before it reaches the status page")
handoverForm = Form("handover", handoverButtons, [commanderField, summaryField, statusField])
handoverButtons = Buttons([publishButton, draftButton], "row")
publishButton = Button("Publish update", @ToAssistant("Publish the incident handover"), "primary")
draftButton = Button("Draft with assistant", @ToAssistant("Draft a customer status update for INC-4821"), "secondary")
commanderField = FormControl("Incident commander", commanderInput)
commanderInput = Input("commander", "your.name", "text", { required: true, minLength: 3 })
summaryField = FormControl("Mitigation summary", summaryArea, "At least 20 characters reach the status page")
summaryArea = TextArea("summary", "What changed and what we are watching", 3, { required: true, minLength: 20 })
statusField = FormControl("Status page", statusSelect)
statusSelect = Select("statuspage", statusItems, "Choose the customer-visible status", { required: true })
statusItems = [SelectItem("Investigating"), SelectItem("Identified"), SelectItem("Monitoring"), SelectItem("Resolved")]
handoverNote = Text("text", "Validation runs locally: required fields and minimum lengths block submission.", null, "text", "sm")
)OUI";

const char* const kPricing = R"OUI($seats = [24]
$plan = "scale"
$billing = "annual"
$addons = { "single_sign_on": true, "audit_log": false, "priority_support": false }
$modules = { "analytics": true, "api_access": true, "data_residency": false }

seatCount = @Sum($seats)
planRate = $plan == "starter" ? 12 : ($plan == "scale" ? 29 : 54)
discount = $billing == "annual" ? 0.8 : 1
subtotal = @Round(seatCount * planRate * discount, 2)
addonSum = ($addons.single_sign_on == true ? 250 : 0) + ($addons.audit_log == true ? 400 : 0) + ($addons.priority_support == true ? 900 : 0)
monthly = @Round(subtotal + addonSum, 2)
annualTotal = @Round(monthly * 12, 0)
perSeat = @Round(monthly / seatCount, 2)
moduleCount = ($modules.analytics == true ? 1 : 0) + ($modules.api_access == true ? 1 : 0) + ($modules.data_residency == true ? 1 : 0)
seatLabel = "" + seatCount + " seats"
planLabel = $plan == "starter" ? "Starter" : ($plan == "scale" ? "Scale" : "Enterprise")
billingLabel = $billing == "annual" ? "Annual · 20% off" : "Monthly · list price"
totalText = "$" + @Round(monthly, 0)
annualText = "$" + annualTotal
perSeatText = "$" + perSeat

root = Stack([header, configRow, summaryRow, actionRow], "column", "l", "stretch", "start", false)

header = CardHeader("Pricing configurator", "Every number below recomputes locally, with zero model round-trip")

configRow = Stack([seatCard, planCard, addonCard], "row", "m", "stretch", "start", true)
seatCard = Card([seatHead, seatSlider, seatNote])
seatHead = CardHeader("Seats", "Per active user, billed " + $billing)
seatSlider = Slider("seats", "discrete", 5, 250, 1, [24], "Active seats", null, $seats)
seatNote = Text("text", seatLabel + " at $" + planRate + " per seat", null, "text", "sm")
planCard = Card([planHead, planGroup])
planHead = CardHeader("Plan", "Pick a feature tier")
planGroup = RadioGroup("plan", planItems, "scale", null, $plan)
planItems = [RadioItem("Starter", "$12 per seat · 5 projects", "starter"), RadioItem("Scale", "$29 per seat · unlimited projects", "scale"), RadioItem("Enterprise", "$54 per seat · SSO and audit", "enterprise")]
addonCard = Card([addonHead, addonSwitches, moduleGroup])
addonHead = CardHeader("Add-ons", "Toggle to watch the total move")
addonSwitches = SwitchGroup("addons", addonItems, "card", $addons)
addonItems = [SwitchItem("single_sign_on", null, "card", true), SwitchItem("audit_log", null, "card", false), SwitchItem("priority_support", null, "card", false)]
moduleGroup = CheckBoxGroup("modules", moduleItems, null, $modules)
moduleItems = [CheckBoxItem("analytics", null, null, true), CheckBoxItem("api_access", null, null, true), CheckBoxItem("data_residency", null, null, false)]

summaryRow = Stack([totalCard, breakdownCard], "row", "m", "stretch", "start", true)
totalCard = Card([totalHead, totalRow])
totalHead = CardHeader("Your monthly total", "Sums seats, plan rate, billing discount and add-ons")
totalRow = Stack([totalMetric, totalMeta], "row", "l", "end", "between", true)
totalMetric = MetricIndicatorInline(totalText, planLabel + " · " + billingLabel, trendUp)
totalMeta = EntityList(summaryRows, "default", summaryHeader, summaryFooter)
summaryRows = [{ left: "Per seat", right: perSeatText, rightVariant: "number" }, { left: "Annual total", right: annualText, rightVariant: "number" }, { left: "Modules", right: "" + moduleCount + " of 3", rightVariant: "number" }]
summaryHeader = { left: "Summary", right: seatLabel }
summaryFooter = { left: "Due today", right: totalText, rightVariant: "number" }
trendUp = { direction: "up", value: 12.5 }

breakdownCard = Card([breakdownHead, breakdownTable, formulaNote])
breakdownHead = CardHeader("Line items", "What makes up the number above")
itemNames = ["Base subscription", "Add-ons", "Annual discount"]
itemValues = [@Round(seatCount * planRate, 2), addonSum, @Round($billing == "annual" ? -seatCount * planRate * 0.2 : 0, 2)]
itemNotes = ["Seats x plan rate", "SSO, audit and support", "20% for annual billing"]
breakdownTable = Table([Col("Item", itemNames), Col("USD / month", itemValues, "number"), Col("Basis", itemNotes)])
formulaNote = Text("text", "$" + @Round(perSeat, 2) + " per seat · " + billingLabel + " · " + moduleCount + " modules enabled", null, "text", "sm")

actionRow = Stack([quoteButton, compareButton, resetButton], "row", "m", "center", "start", true)
quoteButton = Button("Send quote to assistant", @ToAssistant("Send a formal quote for " + seatLabel + " on the " + planLabel + " plan"), "primary")
compareButton = Button("Compare annual vs monthly", Action([@Set($billing, "annual"), @ToAssistant("Compare annual and monthly pricing for this configuration")]), "secondary")
resetButton = Button("Reset configuration", Action([@Reset($seats), @Reset($plan), @Reset($billing), @Reset($addons), @Reset($modules)]), "tertiary")
)OUI";

const char* const kGallery = R"OUI($showModal = false
$showCallout = true
trendUp = { direction: "up", value: 3.4 }

root = Stack([header, galleryTabs], "column", "l", "stretch", "start", false)

header = CardHeader("Component gallery", "Every component in the standard library, rendered natively by Dear ImGui and ImPlot")

galleryTabs = Tabs([overviewTab, chartsTab, dataTab, formsTab, cardsTab])
overviewTab = TabItem("overview", "Overview", [overviewIntro, contentCard, mediaCard, modalDemo])
chartsTab = TabItem("charts", "Charts", [chartsIntro, chartRowOne, chartRowTwo, chartRowThree, chartRowFour])
dataTab = TabItem("data", "Data", [dataIntro, tableCard, editableCard, entityCard, listCard, stepsCard, tabsDemo, accordionDemo])
formsTab = TabItem("forms", "Forms", [formsIntro, formCard, buttonRow])
cardsTab = TabItem("cards", "Cards", [cardsIntro, snippetCard, overviewCard, compositeCard, contextCard, visualCard, calloutCard])

overviewIntro = InlineHeader("Overview", "Typography, tags, icons, metrics, code, markdown and media")
contentCard = Card([contentHead, textRow, tagRow, metricRow, divider1, markdownBlock, codeBlock])
contentHead = CardHeader("Typography and data display", "Every inline text primitive on one surface")
textRow = Stack([textWidget, boldWidget, labelWidget, textContentBlock, metricInlineWidget, metricStrikeWidget], "row", "m", "stretch", "start", true)
textWidget = Text("text", "Revenue", "+8.2%", "metric", "md")
boldWidget = BoldText("number", "$1,204", "+3.4%", "metric", "md")
labelWidget = Label("Account")
textContentBlock = TextContent("Body copy with a slightly longer sentence so wrapping is exercised properly.", "default")
metricInlineWidget = MetricIndicatorInline("$48,200", "MRR", trendUp)
metricStrikeWidget = MetricIndicatorWithStrikethrough("$52,000", "ARR", "$48,000", trendUp)
tagRow = Stack([tagWidget, tagBlock, iconWidget, iconButtonWidget, iconTextWidget], "row", "m", "center", "start", true)
tagWidget = Tag("Live", null, "sm", "info")
tagBlock = TagBlock(["alpha", "beta", "gamma"], "sm")
iconWidget = Icon("circle-dollar-sign", "finance")
iconButtonWidget = IconButton("Refresh", refreshIcon, null, "secondary", "small", "circle")
refreshIcon = Icon("refresh", "actions")
iconTextWidget = IconText(boltIcon, "info", "m", "Fast", "Sub-second streaming", true, "horizontal")
boltIcon = Icon("zap", "energy")
metricRow = Stack([calloutInfo, textCallout, calloutSuccess], "column", "s")
calloutInfo = Callout("info", "Heads up", "Callouts surface notable status without breaking the flow.", $showCallout)
calloutSuccess = Callout("success", "Saved", "Your changes are live.", null)
textCallout = TextCallout("warning", "Check the numbers", "Text callouts are a lighter, inline variant.")
divider1 = Separator("horizontal", false)
markdownBlock = MarkDownRenderer(markdownText, "sunk")
markdownText = "# Release notes\n\nShipped **streaming** tables, `ImPlot` charts and *reactive* bindings.\n\n- Native renderer\n- 82 components\n\n> Every prop is positionally typed.\n\n[Docs](https://www.openui.com/docs)\n\n```python\nprint(\"hi\")\n```"
codeBlock = CodeBlock("cpp", "int total = 0;\nfor (int i = 0; i < 3; i++) {\n  total += i;\n}\nreturn total;")

mediaCard = Card([mediaHead, imageRow, imageGalleryWidget, imageTextRow])
mediaHead = CardHeader("Media", "Images fall back to procedural placeholders when no texture provider is set")
imageRow = Stack([imageWidget, imageBlockWidget], "row", "m", "stretch", "start", true)
imageWidget = Image("Quarterly chart", null)
imageBlockWidget = ImageBlock("https://example.com/hero.png", "Hero")
imageGalleryWidget = ImageGallery([{ src: "https://example.com/1.png", alt: "One", details: "First" }, { src: "https://example.com/2.png", alt: "Two", details: "Second" }])
imageTextRow = Stack([imageTextWidget, imageTextLargeWidget], "row", "m", "stretch", "start", true)
imageTextWidget = ImageText("https://example.com/a.png", "Avatar", "Ada Lovelace", "Engineering", true, "horizontal", 56)
imageTextLargeWidget = ImageTextLarge("https://example.com/b.png", "Team", "Platform team", "Six engineers", false)

modalDemo = Stack([modalButton, modalBlock, carouselBlock], "row", "m", "center", "start", true)
modalButton = Button("Open dialog", Action([@Set($showModal, true)]), "primary")
modalBlock = Modal("Reactive dialog", $showModal, [modalBody, modalClose], "md")
modalBody = TextContent("Modals bind to a reactive boolean; the close button writes it back.", "default")
modalClose = Button("Close", Action([@Set($showModal, false)]), "secondary")
carouselBlock = Carousel([slide1, slide2], "card")
slide1 = [textContentBlock, tagWidget]
slide2 = [textWidget, tagBlock]

chartsIntro = InlineHeader("Charts", "Bar, line, area, horizontal bar, pie, radial, radar, stacked bar and scatter on one ImPlot surface")
labelsQ = ["Q1", "Q2", "Q3", "Q4"]
seriesA = Series("Product A", [120, 150, 180, 210])
seriesB = Series("Product B", [90, 110, 140, 160])
barChart = BarChart(labelsQ, [seriesA, seriesB], "grouped", "Quarter", "Revenue (k)", 220)
lineChart = LineChart(labelsQ, [seriesA, seriesB], "natural", "Quarter", "Revenue (k)", 220)
areaChart = AreaChart(labelsQ, [seriesA], "step", "Quarter", "Revenue (k)", 200)
hbarChart = HorizontalBarChart(labelsQ, [seriesA, seriesB], "stacked", "Revenue (k)", "Quarter")
pieChart = PieChart(["A", "B", "C"], [42, 31, 27], "donut", "circular")
sliceCpu = Slice("CPU", 72)
sliceMemory = Slice("Memory", 45)
radialChart = RadialChart([sliceCpu, sliceMemory])
radarSeriesA = Series("Hero", [8, 6, 9, 5])
radarSeriesB = Series("Villain", [6, 9, 4, 7])
radarChart = RadarChart(["Speed", "Power", "Agility", "Defense"], [radarSeriesA, radarSeriesB])
stackedBar = SingleStackedBarChart(["Direct", "Search", "Social"], [55, 30, 15])
scatterA = ScatterSeries("Current", [Point(1, 2, 1), Point(2, 4, 2), Point(3, 3, 1)])
scatterB = ScatterSeries("Previous", [Point(1.5, 3), Point(2.5, 2)])
scatterChart = ScatterChart([scatterA, scatterB], "Spend", "Revenue")
chartRowOne = Stack([barChart, lineChart], "row", "m", "stretch", "start", true)
chartRowTwo = Stack([areaChart, pieChart], "row", "m", "stretch", "start", true)
chartRowThree = Stack([radarChart, scatterChart], "row", "m", "stretch", "start", true)
chartRowFour = Stack([hbarChart, radialChart, stackedBar], "row", "m", "stretch", "start", true)

dataIntro = InlineHeader("Data and layout", "Tables, editable grids, entity rows, lists, steps, tabs, accordions and dialogs")
tableCard = Card([tableHead, tableBlock])
tableHead = CardHeader("Regional revenue", "Column-oriented Table")
tableNames = ["North", "South", "East"]
tableValues = [128400, 96700, 45200]
tableStatus = ["open", "closed", "open"]
colName = Col("Region", tableNames)
colValue = Col("Revenue", tableValues, "number")
colStatus = Col("Status", tableStatus)
tableBlock = Table([colName, colValue, colStatus])
editableCard = Card([editHead, editableBlock])
editHead = CardHeader("Inventory", "EditableTable with a select column")
editColumns = [{ type: "text", key: "sku", header: "SKU" }, { type: "number", key: "qty", header: "Qty" }, { type: "select", key: "status", header: "Status", options: [{ value: "open", label: "Open" }, { value: "done", label: "Done" }] }]
editRows = [{ id: "r1", values: ["A-100", "12", "open"] }, { id: "r2", values: ["B-220", "4", "done"] }]
editableBlock = EditableTable("inventory", editColumns, editRows)
entityCard = Card([entityHead, entityBlock])
entityHead = CardHeader("Plan usage", "EntityList with header, rows and footer")
entityRows = [{ left: "Seats", right: "12", rightVariant: "number" }, { left: "Storage", right: "512 GB", rightVariant: "number" }]
entityHeader = { left: "Plan", right: "Team" }
entityFooter = { left: "Total", right: "$480", rightVariant: "number" }
entityBlock = EntityList(entityRows, "default", entityHeader, entityFooter)
listCard = Card([listHead, listBlock])
listHead = CardHeader("Runbook", "ListBlock with numbered rows")
li1 = ListItem("Design review", "Thursday 10:00", null, "Open", @ToAssistant("Open design review"))
li2 = ListItem("Ship renderer", "Friday 16:00", null, "Open", @ToAssistant("Ship renderer"))
listBlock = ListBlock([li1, li2], "number", "default")
stepsCard = Card([stepsHead, stepsBlock])
stepsHead = CardHeader("Pipeline", "Steps with details")
stepsBlock = Steps([step1, step2, step3])
step1 = StepsItem("Scope", "Collect the components and their props.")
step2 = StepsItem("Render", "Stream the tree into ImGui.")
step3 = StepsItem("Verify", "Run the conformance and coverage suites.")
tabsDemo = Card([tabsHead, innerTabs])
tabsHead = CardHeader("Tabs", "Nested tabs keep their own selection")
innerTabs = Tabs([tab1, tab2])
tab1 = TabItem("overview", "Overview", [textContentBlock])
tab2 = TabItem("detail", "Detail", [cardBodyText])
cardBodyText = TextContent("All numbers are synthetic and generated for the renderer test.", "small")
accordionDemo = Accordion([acc1, acc2])
acc1 = AccordionItem("one", "How do bindings work?", [textContentBlock])
acc2 = AccordionItem("two", "What about validation?", [cardBodyText])

formsIntro = InlineHeader("Forms", "Inputs, selects, text areas, date pickers, sliders, chips and validated forms")
formCard = Card([formHead, formBlock])
formHead = CardHeader("Contact form", "Required rules validate before submission")
formBlock = Form("contact", formButtons, [nameField, emailField, countryField, bioField, dateField, sliderField, cbGroup, radioGroup, swGroup, chipsGroup, optionGroup])
formButtons = Buttons([submitButton, cancelButton], "row")
submitButton = Button("Submit", @ToAssistant("Submit contact"), "primary")
cancelButton = Button("Cancel", @Reset($showModal), "secondary")
nameField = FormControl("Full name", nameInput, "As it appears on your ID")
nameInput = Input("fullname", "Ada Lovelace", "text", { required: true })
emailField = FormControl("Email", emailInput)
emailInput = Input("email", "you@example.com", "email", { required: true, email: true })
countryField = FormControl("Country", countrySelect)
countrySelect = Select("country", countryItems, "Choose a country", { required: true })
countryItems = [SelectItem("us"), SelectItem("uk")]
bioField = FormControl("Bio", bioArea)
bioArea = TextArea("bio", "Tell us about yourself", 3)
dateField = FormControl("Start date", dateFieldInput)
dateFieldInput = DatePicker("start", "single", null, null)
sliderField = FormControl("Budget", budgetSlider)
budgetSlider = Slider("budget", "continuous", 0, 100, 5, [40], "Budget", null, null)
cbGroup = CheckBoxGroup("interests", cbItems, null, null)
cbItems = [CheckBoxItem("news", null, null, true), CheckBoxItem("offers", null, null, false)]
radioGroup = RadioGroup("plan", radioItems, "one", null, null)
radioItems = [RadioItem("Starter", "Free forever", "one"), RadioItem("Pro", "$20 per seat", "two")]
swGroup = SwitchGroup("alerts", swItems, "card", null)
swItems = [SwitchItem("email", null, "card", true), SwitchItem("push", null, "card", false)]
chipsGroup = Chips("tags", "multiple", chipItems, null, ["a"])
chipItems = [ChipItem("a", "Alpha", null, false), ChipItem("b", "Beta", null, false)]
optionGroup = OptionCards("options", "single", optionItems, null, "o1")
optionItems = [OptionCard("o1", "Starter", "$0 per month", null, false), OptionCard("o2", "Pro", "$20 per month", null, false)]
buttonRow = Stack([primaryButton, secondaryButton, tertiaryButton], "row", "m", "center", "start", true)
primaryButton = Button("Primary", @ToAssistant("Primary action"), "primary")
secondaryButton = Button("Secondary", @ToAssistant("Secondary action"), "secondary")
tertiaryButton = Button("Tertiary", @OpenUrl("https://www.openui.com/docs"), "tertiary")

cardsIntro = InlineHeader("Cards and callouts", "Snippet, overview, composite, context and visual card blocks")
snippetCard = SnippetCardBlock([snippet1, snippet2], "grid", true, null, 12)
snippet1 = SnippetCardItem("s1", iconTextWidget, boldWidget)
snippet2 = SnippetCardItem("s2", iconTextWidget, metricInlineWidget)
overviewCard = OverviewCardBlock([overview1, overview2], "grid", true)
overview1 = OverviewCardItem("o1", iconTextWidget, metricInlineWidget)
overview2 = OverviewCardItem("o2", iconTextWidget, metricStrikeWidget)
compositeCard = CompositeCardBlock([composite1, composite2], "grid", true, null, 12)
composite1 = CompositeCardItem("p1", iconTextWidget, [boldWidget, tagBlock], compositeFooter)
composite2 = CompositeCardItem("p2", iconTextWidget, [cardBodyText], null)
compositeFooter = { price: BoldText("number", "$99", null, "text", "md"), button: buyButton }
buyButton = Button("Buy", @ToAssistant("Buy plan"), "primary")
contextCard = ContextCardBlock([context1, context2], "grid", true)
context1 = ContextCardItem("c1", "Region", "Northern Europe is growing fastest.", null, null, null)
context2 = ContextCardItem("c2", "Segment", "Enterprise expansion drives the quarter.", "gray", null, null)
visualCard = VisualCardBlock([visual1, visual2], "carousel", true)
visual1 = VisualCardItem(boldWidget, "v1", "https://example.com/one.png", tagWidget, "Mountain")
visual2 = VisualCardItem(boldWidget, "v2", null, tagBlock, "Desert")
calloutCard = Card([calloutHead, textCallout, calloutSuccess])
calloutHead = CardHeader("Callouts", "Status callouts on a card surface, with semantic tones")
)OUI";

const char* const kStress = R"OUI($sortDir = "desc"
$filters = { "only_blocked": false }
$showRules = false
$threshold = [250]

rows = [{ name: "checkout-api", owner: "payments-core", p95: 420, status: "blocked" }, { name: "payments", owner: "payments-core", p95: 610, status: "blocked" }, { name: "cart", owner: "storefront", p95: 240, status: "ok" }, { name: "search", owner: "discovery", p95: 180, status: "ok" }, { name: "notifications", owner: "messaging", p95: 95, status: "ok" }, { name: "recommendations", owner: "discovery", p95: 320, status: "degraded" }, { name: "inventory", owner: "catalog", p95: 140, status: "ok" }, { name: "tax-engine", owner: "payments-core", p95: 505, status: "blocked" }]
visible = $filters.only_blocked == true ? @Filter(rows, "status", "==", "blocked") : rows
ordered = @Sort(visible, "p95", $sortDir)
p95List = ordered.p95
serviceCount = @Count(ordered)
worstP95 = @Max(p95List)
avgP95 = @Round(@Avg(p95List), 0)
blockedCount = @Count(@Filter(rows, "status", "==", "blocked"))
overThreshold = @Count(@Filter(rows, "p95", ">", 300))
healthNote = $filters.only_blocked == true ? "Blocked services only" : "All services in view"

root = Stack([header, controlsRow, kpiRow, queueCard, rulesModal], "column", "l", "stretch", "start", false)

header = CardHeader("Streaming and reactive stress", "One program with live $state, @Each, @Filter, @Sort and a modal toggle")

controlsRow = Stack([sortField, filterField, thresholdField, rulesField], "row", "l", "end", "start", true)
sortField = Stack([sortLabel, sortGroup], "column", "xs", "stretch", "start", false)
sortLabel = Label("Sort p95")
sortGroup = RadioGroup("sort", sortItems, "desc", null, $sortDir)
sortItems = [RadioItem("Ascending", "Fastest first", "asc"), RadioItem("Descending", "Slowest first", "desc")]
filterField = Stack([filterLabel, filterSwitch], "column", "xs", "stretch", "start", false)
filterLabel = Label("Filter")
filterSwitch = SwitchGroup("filter", filterItems, "clear", $filters)
filterItems = [SwitchItem("only_blocked", null, "clear", false)]
thresholdField = Stack([thresholdLabel, thresholdSlider], "column", "xs", "stretch", "start", false)
thresholdLabel = Label("Alert threshold (ms)")
thresholdSlider = Slider("threshold", "discrete", 100, 600, 25, [250], null, null, $threshold)
rulesField = Stack([rulesLabel, rulesButton], "column", "xs", "stretch", "start", false)
rulesLabel = Label("Docs")
rulesButton = Button($showRules ? "Hide rules" : "Streaming rules", Action([@Set($showRules, true)]), "tertiary")

kpiRow = Stack([kpiCount, kpiWorst, kpiAvg, kpiOver, kpiHealth], "row", "m", "stretch", "start", true)
kpiCount = MetricIndicatorInline("" + serviceCount, "Services after filters")
kpiWorst = MetricIndicatorInline(worstP95 + " ms", "Slowest p95 in view", trendDown)
kpiAvg = MetricIndicatorInline(avgP95 + " ms", "Average p95")
kpiOver = MetricIndicatorInline("" + overThreshold, "Above the 300 ms alert line")
kpiHealth = MetricIndicatorInline("" + blockedCount + " blocked", healthNote)

queueCard = Card([queueHead, queueTable, cardList])
queueHead = CardHeader("Service queue", "Rows come from @Each over @Sort(@Filter(rows))")
queueTable = Table([Col("Service", @Each(ordered, "r", r.name)), Col("p95 (ms)", @Each(ordered, "r", r.p95), "number"), Col("Status", @Each(ordered, "r", r.status))])
cardList = Stack(cards, "column", "s")
cards = @Each(ordered, "r", Stack([Text("text", r.name, r.owner, "text", "md"), Text("number", r.p95 + " ms", r.status, "metric", "sm")], "row", "m", "center", "between", true))

rulesModal = Modal("Streaming and reactivity", $showRules, [rulesText, rulesClose], "md")
rulesText = MarkDownRenderer(rulesMarkdown, "sunk")
rulesMarkdown = "### What recomputes\n\n- `$sortDir` drives `@Sort`\n- `$filters.only_blocked` drives `@Filter`\n- `@Each` rebuilds the cards, the table columns and the KPIs\n\n> `$threshold` is written by the slider and read back by the summary line."
rulesClose = Button("Got it", Action([@Set($showRules, false)]), "primary")

trendDown = { direction: "down", value: 4.2 }
)OUI";

struct PresetRow {
  DemoPreset preset;
};

const std::vector<PresetRow>& presets() {
  static const std::vector<PresetRow> table = {
      {"tokyo-weekend", "Tokyo weekend planner", "Itinerary tabs, day filter, budget table, pinned plan",
       "Plan a two-day Tokyo weekend for two travellers with an itinerary, budget table and pinned day filter.",
       kTokyo},
      {"saas-revenue", "SaaS revenue & burn", "ImPlot charts, quarter and region filters, reactive KPIs",
       "Build a SaaS revenue and burn dashboard with bar, line, area and pie charts that react to quarter and region filters.",
       kSaas},
      {"incident-war-room", "Incident war-room", "Live severity, ack flow, editable services, validated handover",
       "Show a live SEV-1 incident war-room with an acknowledgement flow, editable service table and a validated handover form.",
       kIncident},
      {"pricing-configurator", "Pricing configurator", "Sliders, switches, radios, checkboxes, computed totals",
       "Create an interactive pricing configurator where seats, plan, billing and add-ons recompute the monthly total locally.",
       kPricing},
      {"component-gallery", "Component gallery", "Every standard component across five tabs",
       "Render a gallery of every standard OpenUI component across tabs for overview, charts, data, forms and cards.",
       kGallery},
      {"streaming-stress", "Streaming & reactive stress", "Live $state, @Each, @Filter, @Sort and a modal",
       "Stress-test streaming and reactivity with a filterable, sortable service queue rendered through @Each with a modal.",
       kStress},
  };
  return table;
}

int clampIndex(int index) {
  const int count = static_cast<int>(presets().size());
  if (count == 0) return 0;
  if (index < 0) return 0;
  if (index >= count) return count - 1;
  return index;
}

} // namespace

int presetCount() { return static_cast<int>(presets().size()); }

const DemoPreset& presetAt(int index) { return presets()[static_cast<size_t>(clampIndex(index))].preset; }

const char* presetSource(int index) { return presetAt(index).source; }

std::string presetTitle(int index) { return presetAt(index).title; }

std::string presetExamplePrompt(int index) { return presetAt(index).prompt; }

} // namespace openui::app
