-- Case Dispatch. Independent, player-requested investigations in Key Lento.
-- Coordinates follow the local Florinida FR station and surveyed call sites.
local Desk = {}
local sites = {
    sunset={"Sunset Dr",-2782.817,-6199.292,2.698},
    bend={"Surfside Dr west",-2655.993,-6355.917,2.959},
    surf={"Surfside Dr",-2566.402,-6238.235,3.793},
    east={"Surfside Dr east",-2477.405,-6121.519,2.483},
    bridge={"Sunbelt Hwy south",-2957.352,-6493.280,4.300},
    mile={"Sunbelt Hwy west",-3156.176,-6572.124,3.212},
    turn={"Sunbelt Hwy junction",-2515.479,-6012.058,1.133736},
    north={"Sunbelt Hwy north",-2424.858,-5867.774,3.658},
    palm={"Peach Palm Dr",-2430.594,-5673.134,2.902},
    palms={"Peach Palm Dr east",-2272.939,-5508.980,2.956},
    fuel={"Arrow Gas",-2143.64,-5226.41,3.51},
    camera={"Sunbelt Hwy east",-2136.321,-5542.804,4.813},
    store={"Ocean Sound Rd",-2003.62,-5352.98,5.17},
}

-- Each lead has a location, action, gesture and finding. Answers include feedback.
local cases = {
    {
        name="Hit and run", brief="A cyclist was struck on Sunset Drive. Check the debris and trace the vehicle.",
        leads={
            {"sunset","Inspect the debris","inspect","A right mirror cap has white paint over a blue base. A label reads FLEET 62."},
            {"surf","Interview the cyclist","listen","I only saw the back. There was a ladder on top and one tail light was out."},
            {"turn","Review traffic footage","scan","A white van with a ladder passes at 07:12. Its right mirror is bare. Door number 62."},
        },
        answers={{"Locate the blue coupe","Blue is an older layer of paint. Check the fleet number."},
            {"Locate white utility van 62","Fleet 62 matches the cap, ladder and missing mirror. Vehicle alert filed."},
            {"Close as a solo crash","The broken part and video both point to a second vehicle."}}, correct=2,
    },
    {
        name="The second tow",brief="A car is missing from Surfside Drive. Two tow trucks were seen in the area.",
        leads={
            {"bend","Check the parking space","inspect","Blue chalk on the curb reads 18:40. No broken glass. The missing car is a gray sedan."},
            {"bridge","Take a witness statement","listen","A red hook truck took the sedan before sunset. A county flatbed came by later."},
            {"mile","Check the tow log","scan","The only county order was sent at 19:10. The flatbed reported the space empty."},
        },
        answers={{"Trace the red hook truck","The first removal predates the order. The red truck is the lead."},
            {"Refer owner to county impound","The county truck returned empty."},
            {"Flag the flatbed as stolen","The county confirmed its flatbed checked in at the scene."}}, correct=1,
    },
    {
        name="Missing night worker",brief="A night worker missed a ride home. Start at the junction and check the last sighting.",
        leads={
            {"turn","Interview the driver","listen","She missed my bus at 11. She usually walks to the station if I leave without her."},
            {"east","Check the call record","scan","Her phone went flat at 11:03. The last call was to her sister asking for a lift."},
            {"sunset","Take the family statement","listen","Her sister puts her on the line. She confirms her identity and says she is safe at home."},
        },
        answers={{"Start a vehicle pursuit","No vehicle was reported taking her against her will."},
            {"Report a stolen phone","A flat battery explains the lost signal."},
            {"Confirm welfare and close","Identity and welfare confirmed directly. Missing person alert withdrawn."}}, correct=3,
    },
    {
        name="The false alarm",brief="Repeated overnight alarms on Peach Palm Drive. Check the door and the power supply.",
        leads={
            {"palm","Inspect the rear door","inspect","The door is locked. Paint is intact around the latch. The alarm log says AC LOSS."},
            {"palms","Interview a neighbor","listen","Every time that alarm rang, my kitchen clock reset. Three times since midnight."},
            {"camera","Review utility events","scan","Three voltage drops match all three alarms. No door or motion sensor activated."},
        },
        answers={{"Report a faulty door latch","The contact sensor never tripped."},
            {"Refer to utilities and alarm service","All events match the outages. The owner has been advised to check battery backup."},
            {"Issue a burglary alert","There is no entry signal or visible damage."}}, correct=2,
    },
    {
        name="Swapped plates",brief="Two vehicles share the same registration. Compare the store footage with the fuel receipt.",
        leads={
            {"store","Review the store camera","scan","Plate KJ82 is on a black pickup at 14:03. The rear window has a star crack."},
            {"fuel","Check the pump receipt","inspect","A silver hatchback used plate KJ82 at 14:04. Its permit shows VIN ending 184."},
            {"camera","Compare registration records","scan","KJ82 belongs to a silver hatchback with VIN ending 184. No plate transfer on file."},
        },
        answers={{"Flag the black pickup for a stop","The hatchback matches the registration and VIN. The pickup is using a duplicate plate."},
            {"Flag the silver hatchback","That vehicle matches both identifiers."},
            {"Close as a camera timing error","Clock drift cannot account for two different vehicles."}}, correct=1,
    },
    {
        name="The missing delivery",brief="A clinic shipment never arrived. Find the courier and trace the seal number.",
        leads={
            {"north","Read the shipping note","inspect","Order 418 goes to the clinic. The insulated box has seal 733. It must stay cold."},
            {"palm","Interview the courier","listen","My scanner was down. I left box 733 at the shop freezer while I called the clinic."},
            {"store","Check the freezer log","inspect","Box 733 is signed in, unopened, at two degrees. The clinic confirms a driver is en route."},
        },
        answers={{"Report the courier for theft","The courier left a matching signed record."},
            {"Discard the shipment","No damage or loss of refrigeration was recorded."},
            {"Confirm a supervised handoff","The seal matches and the box stayed cold. The clinic has accepted custody."}}, correct=3,
    },
    {
        name="A dollar for rescue",brief="A donor on Peach Palm Drive doubts a rescue fund collector. Follow the money.",
        leads={
            {"palm","Read the donor's receipt","inspect","A $40 gift went to Harbor Tickets. The receipt bears the rescue fund logo and booth number 8."},
            {"store","Interview the organizer","listen","We do use Harbor Tickets for the raffle. But this year we only set up six booths."},
            {"camera","Check the payment report","scan","Booths 1 to 6 paid the fund. Booth 8 sent $40 to a private account using a copy of the logo."},
        },
        answers={{"Flag the whole raffle","The first six booths sent their proceeds to the rescue fund."},
            {"Clear all the collectors","Harbor Tickets handled both the real raffle and the unauthorized collection."},
            {"Trace booth 8's payments","The receipt links the donor to the extra booth. Its proceeds went to a private account."}}, correct=3,
    },
    {
        name="Three flats",brief="Three drivers on Surfside Drive found flat tires. One thinks someone targeted their cars.",
        leads={
            {"surf","Examine a damaged tire","inspect","A short roofing nail with a green cap is stuck in the tread. The sidewall is intact."},
            {"bend","Compare the drivers' routes","listen","We all parked in different places. The only road we shared was the stretch by the bridge."},
            {"bridge","Check the approach lane","scan","A torn box lies beside the lane. Green-capped nails trail from it into the tire tracks."},
        },
        answers={{"Request a road sweep at the bridge","The spill matches the puncture and the route all three drivers took. Road crew dispatched."},
            {"Search the Surfside parking lot","Only one of the three drivers parked there."},
            {"Report three slashed tires","The tire shows a puncture through the tread and no cuts."}}, correct=1,
    },
    {
        name="The blue guitar",brief="Two musicians claim one blue guitar after a show on Ocean Sound Road. Identify the owner.",
        leads={
            {"store","Record both claims","listen","Jo says the case bears her initials. Max says a shop once repaired a split under the bridge."},
            {"fuel","Examine the guitar","inspect","The case reads J.R. Inside the guitar, a repair label covers a seam. The serial ends in 619."},
            {"palms","Check the repair ledger","scan","Max owns blue guitar 619. Jo's identical guitar is 691. The shop still has hers for tuning."},
        },
        answers={{"Release the guitar to Jo","The initials identify the case. Jo's guitar is still at the shop."},
            {"Return 619 to Max and separate the case","The repair and serial match Max's record. Jo gets her case back."},
            {"Log 619 as unclaimed","The serial number identifies a registered owner who is present."}}, correct=2,
    },
    {
        name="Two sharp cracks",brief="Callers heard possible gunfire near Sunbelt Highway. Compare the reports with local footage.",
        leads={
            {"bridge","Interview the first caller","listen","Two cracks, a second apart. I saw a flash next to a red coupe. A truck was pulling away."},
            {"mile","Replay the truck camera","scan","The truck's rear camera shows a puff at the coupe's tailpipe with each crack."},
            {"bend","Check the coupe driver's video","scan","A second angle shows both flashes coming from the exhaust as the driver lifts off the gas."},
        },
        answers={{"Trace the departing truck","Its rear camera recorded the sounds coming from the coupe behind it."},
            {"Report likely exhaust backfire","Two recordings tie both flashes and sounds to the same tailpipe. Dispatch updated."},
            {"Report shots from the coupe window","Neither recording shows a flash at the window. Check the source of the light."}}, correct=2,
    },
    {
        name="The plaster trail",brief="Someone dumped building waste off Sunset Drive. Identify the vehicle that left it there.",
        leads={
            {"sunset","Examine the pile","inspect","Broken pink plasterboard covers a fresh tire print. The top sheet is stamped LOT J4."},
            {"east","Question the site foreman","listen","Two trucks hauled J4 today. Red 14 and green 41. I saw both leave here full."},
            {"turn","Check the landfill log and footage","scan","Red 14 arrived full at the landfill. Video shows green 41 leaving Sunset empty, its gate dusted pink."},
        },
        answers={{"Follow up with the driver of 41","The green truck left the dump site empty. Its load and the dust match the waste."},
            {"Cite the driver of 14","The red truck delivered its full load to the landfill."},
            {"Clear both trucks","Only one has a weigh ticket for the plasterboard. Check the Sunset footage."}}, correct=1,
    },
    {
        name="Broken transmission",brief="A stranded boater's radio cut out. Help marine rescue choose a search area.",
        leads={
            {"fuel","Interview the radio operator","listen","I heard 'marker six' and 'drifting south.' Both channels have a six. I didn't catch which one."},
            {"camera","Replay the shore recording","scan","Behind the voice, a bell rings three times, pauses, then rings three times again."},
            {"north","Read the channel chart","inspect","East Six has a silent light. West Six has a triple bell. The next marker south of West Six is Four."},
        },
        answers={{"Search south of East Six","The east marker has no bell. Listen for the repeating signal."},
            {"Search north of West Six","The bell fits, but the operator heard the boater drifting south."},
            {"Search from West Six toward Four","The bell identifies West Six. Marine rescue locates the boat near Four."}}, correct=3,
    },
{name="K9 | Lost trail",
brief="A runner is overdue on Surfside Drive. Check the rest stop and narrow the search.",
leads={{"surf",
"Inspect a dropped glove",
"inspect",
"The runner's brother identifies the glove. Blue chalk marks both paths from the rest stop.",
"The dog follows the glove scent east, past the benches."},
{"east",
"Speak with a cyclist",
"listen",
"The runner was limping. I heard her ask how far it was to the covered bus stop.",
"A fresh trail leads away from the cycle lane toward the road."},
{"turn",
"Check the shelter map",
"scan",
"Only the north shelter has a roof. The south shelter was removed last week.",
"The dog picks up the same scent beside the northbound sign."}},
answers={{"Send rescue to the beach",
"No witness saw the runner enter the water."},
{"Check the north shelter",
"Rescue finds the runner sheltering with a sprained ankle."},
{"Search the south bench",
"That shelter was removed. Check the route map."}},
correct=2},
{name="K9 | The empty kennel",
brief="A rescue van arrived one dog short. Check the loading bay on Ocean Sound Road.",
leads={{"store",
"Check the kennel",
"inspect",
"Crate 9 is empty. The latch is intact and a loose green leash is still clipped to the gate.",
"The dog checks the crate and follows a scent to the loading ramp."},
{"fuel",
"Question the driver",
"listen",
"The dog had a green collar. We stopped here at 11. The back doors stayed shut.",
"No trail leads away from the fuel stop."},
{"camera",
"Review loading footage",
"scan",
"At 10:35 a volunteer walks the green collar back inside the clinic before departure.",
"The dog shows no interest in the van parking space."}},
answers={{"Call the clinic to verify custody",
"The clinic confirms the dog stayed for treatment. Manifest corrected."},
{"Search the highway",
"The dog never boarded the van."},
{"Report a theft at the pump",
"The footage places the dog at the clinic before departure."}},
correct=1},
{name="Bridge debris",
brief="Several drivers report a damaged barrier and a trail of debris on Sunbelt Highway.",
leads={{"bridge",
"Identify the debris",
"inspect",
"A steel corner bracket carries fleet code M-17. The barrier has no fresh damage.",
"The dog finds a second broken strap along the shoulder."},
{"mile",
"Read the road crew log",
"scan",
"M-17 identifies a portable sign trailer. It was last moved by contractor West Line.",
"The dog passes the concrete wall without alerting."},
{"bend",
"Interview the crew chief",
"listen",
"Our trailer is missing one bracket and two straps. The sign is still on the shoulder.",
"A loose strap matches the fabric near the trailer."}},
answers={{"Order a barrier replacement",
"The barrier was intact."},
{"Leave the sign in traffic",
"The unsecured sign is still a hazard."},
{"Request traffic cover and recovery",
"West Line secures the trailer and clears the debris under traffic protection."}},
correct=3},
{name="K9 | Missing radio",
brief="A volunteer lost a radio during a storm evacuation. Trace its last transmission.",
leads={{"sunset",
"Check the volunteer bag",
"inspect",
"The pouch is torn. Its inventory card lists radio R17 with an orange cover.",
"The dog tracks from the pouch to a muddy tire print."},
{"bend",
"Interview the shuttle operator",
"listen",
"I moved bags from Sunset to the bridge staging area. One fell when I unloaded.",
"The dog follows the scent up to the shuttle door."},
{"bridge",
"Replay the emergency channel",
"scan",
"R17 keys up with a double beep each time the bridge supply cart moves.",
"The dog indicates beside the cart's rear wheel."}},
answers={{"Search the shuttle depot",
"The signal follows the cart at the bridge."},
{"Inspect the bridge supply cart",
"Radio R17 is wedged under the lower tray. Equipment logged and returned."},
{"Deactivate the entire channel",
"Only one transmitter is stuck. Keep the rescue channel open."}},
correct=2},
{name="A second set of keys",
brief="A shop reports an after-hours entry. Check the access logs before issuing an alert.",
leads={{"store",
"Check the lock",
"inspect",
"There is no damage. Electronic key 36 opened the store at 02:15.",
"The dog follows a path to the service entrance."},
{"palms",
"Ask the closing manager",
"listen",
"Key 36 went to refrigeration service. I thought their appointment was tomorrow.",
"No additional trail leaves the side gate."},
{"palm",
"Read the service ticket",
"scan",
"The manager approved a revised 02:00 visit. Key 36 was returned at 02:48.",
"The dog checks the service van parking area without an alert."}},
answers={{"Confirm an authorized visit",
"The manager verifies the revised appointment. Dispatch cancels the entry alert."},
{"Report a forced lock",
"The lock is undamaged."},
{"List key 36 as stolen",
"The contractor returned the key."}},
correct=1},
{name="K9 | Canal crossing",
brief="A canoe has drifted ashore without its owner. Start at the bridge access.",
leads={{"bridge",
"Inspect the landing",
"inspect",
"The owner's marked life vest is dry on a post. One set of wet prints leads inland.",
"The dog picks up a track leading away from the water."},
{"sunset",
"Ask the bait seller",
"listen",
"A wet paddler came through asking for the nearest public phone. He said his canoe blew away.",
"The trail crosses the road toward the payphones."},
{"surf",
"Contact the rescue desk",
"scan",
"A caller gives the hull number and is waiting with a lifeguard at Surfside. Identity still needs checking.",
"The dog follows the trail to the lifeguard stand."}},
answers={{"Close on the phone report alone",
"Verify the caller first."},
{"Send divers to a different canal",
"Every clue points to the shore."},
{"Verify the paddler with the lifeguard",
"Identity confirmed in person. Rescue returns the canoe and clears the search."}},
correct=3},
{name="Ambulance route",
brief="An ambulance crew needs a clear approach to a stranded patient near Peach Palm Drive.",
leads={{"north",
"Read the detour board",
"scan",
"The west approach has a low clearance of 2.5 m. The ambulance needs 3 m.",
"The dog locates a fallen clearance sign in the grass."},
{"palm",
"Speak to the site marshal",
"listen",
"East gate is full height. I have the key. South gate is still flooded.",
"The dog stops at standing water on the south path."},
{"palms",
"Check the gate sign",
"inspect",
"East service lane has 3.6 m clearance. The marshal confirms the lane is now open.",
"The dog checks the east verge and returns."}},
answers={{"Use the low west approach",
"The ambulance is too tall."},
{"Relay the east gate route",
"The crew reaches the patient using the open service lane."},
{"Send the crew through floodwater",
"The south gate remains flooded."}},
correct=2},
{name="The borrowed trailer",
brief="A rental trailer was reported stolen from Arrow Gas. Verify the unit number.",
leads={{"fuel",
"Check the rental stub",
"inspect",
"The owner reports trailer 81. The printed contract is for 18. Both trailers are white.",
"The dog checks a discarded invoice beside the hitch."},
{"camera",
"Compare the exit footage",
"scan",
"Unit 18 leaves with a pickup. Unit 81 stays behind by a blue compressor.",
"No track leads from the second bay toward the road."},
{"store",
"Call the rental desk",
"listen",
"The renter was authorized for 18. Staff just found 81 parked behind the compressor.",
"The dog checks the return bay without alerting."}},
answers={{"Correct the report and clear the alert",
"Both units accounted for. The owner confirms the number was reversed."},
{"Flag the pickup for theft",
"The contract covers trailer 18."},
{"Report both units missing",
"Staff located 81 on site."}},
correct=1},
{name="School shuttle check",
brief="A school shuttle missed its check-in. Confirm where the passengers transferred.",
leads={{"north",
"Inspect the bay",
"inspect",
"Shuttle 14 left a coolant trail and a note reading Relief 5.",
"The track ends at the second platform."},
{"palm",
"Speak with the driver",
"listen",
"I transferred all eight riders to bus 5. They went east.",
"The dog picks up foot traffic toward the east bay."},
{"palms",
"Verify the roster",
"scan",
"Bus 5 reports eight arrivals. The school confirms each name.",
"A dropped pass matches a rider on the relief bus."}},
answers={{"Report eight missing riders",
"The school verified eight arrivals."},
{"Close the welfare check",
"All riders arrived. Recovery has the disabled shuttle."},
{"Search the west route",
"The replacement went east."}},
correct=2},
{name="K9 | The dropped pack",
brief="A hiker is missing near the highway. Find the last confirmed trail.",
leads={{"mile",
"Check a backpack",
"inspect",
"An initialed pack holds a map with the bridge loop circled.",
"The scent runs toward the bridge."},
{"bridge",
"Ask the ranger",
"listen",
"A hiker with the same initials signed out for Sunset, not the loop.",
"The trail changes direction at the ranger post."},
{"sunset",
"Verify a rescue message",
"scan",
"A broken call mentions a red bench. Only Sunset has red benches.",
"The partner indicates behind the red bench."}},
answers={{"Search the bridge again",
"The hiker signed out of the loop."},
{"Cancel the search",
"The message was cut off."},
{"Direct rescue to Sunset",
"A search crew finds the injured hiker by the red bench."}},
correct=3},
{name="Fuel drive-off",
brief="A driver left Arrow Gas without paying at the counter. Verify the pump record.",
leads={{"fuel",
"Check the receipt",
"inspect",
"Pump four, 31 dollars. The counter printout reads external tender.",
"The dog checks the pump without indicating."},
{"camera",
"Review dash footage",
"scan",
"The driver taps a card at the pump, then waits for a green light.",
"The dog follows a short trail back to the pump."},
{"store",
"Verify settlement",
"listen",
"The bank confirms the exact pump and amount settled two minutes later.",
"No further trail at the counter."}},
answers={{"Record payment and clear",
"Store confirms the missing amount was credited."},
{"Report a stolen card",
"There is no card theft report."},
{"Issue a drive-off alert",
"The transaction settled."}},
correct=1},
{name="Storm closure",
brief="A downed sign has blocked the coastal detour. Locate a clear diversion.",
leads={{"east",
"Check the sign",
"inspect",
"The sign blocks westbound traffic only. Its base is cracked.",
"The dog locates bolts scattered on the west side."},
{"surf",
"Ask a road worker",
"listen",
"The bend is under water. We can send drivers up to the junction.",
"The dog stops short of the flooded edge."},
{"turn",
"Check the signal board",
"scan",
"The junction is open in both directions. Recovery has a truck en route.",
"The shoulder at the junction is clear."}},
answers={{"Send traffic to the bend",
"The bend is flooded."},
{"Divert via the junction",
"Traffic is diverted and the sign crew checks in."},
{"Leave the sign in place",
"It is blocking the westbound lane."}},
correct=2},
{name="K9 | Lost evidence pouch",
brief="A sealed property pouch is missing after a transfer. Reconstruct the handoff.",
leads={{"bend",
"Read the transfer stub",
"inspect",
"Pouch 72 was loaded into a black dispatch bag with a torn strap.",
"The dog finds a loose section of the strap."},
{"sunset",
"Interview the courier",
"listen",
"When the strap broke I used the spare bag. It went to the highway desk.",
"The dog follows a scent toward the courier stop."},
{"turn",
"Reconcile intake",
"scan",
"The highway safe contains a sealed pouch 72 entered as 27. Both seals match the stub.",
"Your partner indicates at the spare bag."}},
answers={{"Destroy the record",
"An audit requires both entries."},
{"Report a broken seal",
"Both seals match."},
{"Reconcile the transposed entry",
"Both custodians sign the correction and verify pouch 72."}},
correct=3},
    {name="Wrong-way headlights",brief="Two drivers report oncoming headlights in the westbound lane. Locate the entry point.",
     leads={{"mile", "Check the road camera", "scan", "A sedan enters against traffic just past the bridge. A second car starts to follow, then stops.", "The dog passes the intact median without reacting."}, {"bridge", "Inspect the ramp", "inspect", "The exit arrow is facing the wrong way. Fresh scrape marks run around its bent post.", "A broken reflector lies by the signpost."}, {"turn", "Speak to the flagger", "listen", "The driver stopped here. They followed the temporary arrow. The permanent signs are still covered.", "Your partner finds the cover straps at the work trailer."}},
     answers={{"Report a race", "Both drivers slowed at the ramp."}, {"Secure the ramp and flag the sign", "The crew corrects the arrow under traffic cover. The driver gives a statement."}, {"Clear the hazard", "More drivers could take the same turn."}},correct=2},
    {name="K9 | The empty school bus",brief="A parent reports a missing child after the afternoon bus run. Check the last stop.",
     leads={{"palm", "Check the bus log", "scan", "Seat 14 was marked off at Peach Palm. A purple backpack remains under the seat.", "The dog picks up the scent from the backpack."}, {"palms", "Ask the crossing guard", "listen", "A child with a yellow umbrella went to the shelter with the librarian when the rain started.", "The trail leads toward the covered walkway."}, {"store", "Check the shelter desk", "inspect", "The librarian is here with a child matching the description. The pickup sheet lists an aunt.", "The dog settles beside the yellow umbrella."}},
     answers={{"Verify identities and coordinate pickup", "The guardian confirms the pickup contact. The family reunites at the desk."}, {"Release to the first caller", "The caller has not been identified."}, {"Search the bus depot", "The guard saw the child leave the bus."}},correct=1},
    {name="The duplicate plate",brief="A patrol camera flags the same plate on two different vehicles. Check the registration trail.",
     leads={{"camera", "Compare camera frames", "scan", "One frame shows a white van. Another shows a green hatchback three minutes later. Both read L48.", "The dog finds a dropped plastic plate frame."}, {"fuel", "Speak with the owner", "listen", "My hatchback was here all morning. The mechanic signed the inspection slip at nine.", "Your partner locates a loose fastener near the bay."}, {"north", "Verify the plate return", "inspect", "The return confirms the hatchback. A close image of the van shows a printed copy taped over its plate.", "The dog finds a strip of backing paper at the pullout."}},
     answers={{"Impound the hatchback", "Its registration and service record match."}, {"Mark a camera fault", "The two frames show different plate materials."}, {"Issue an alert for the van", "The van description and images go to road patrol. The owner receives a case number."}},correct=3},
    {name="Pier distress signal",brief="An emergency beacon is transmitting near the waterfront. Reconcile the crew count.",
     leads={{"east", "Check the launch sheet", "inspect", "The boat left with three people and one emergency beacon numbered 81.", "The dog indicates a wet life vest under the bench."}, {"surf", "Speak to the skipper", "listen", "All three of us returned. A dockhand carried our kit to the repair shop.", "Your partner follows the wet gear trail inland."}, {"bend", "Confirm with marine dispatch", "scan", "All three passengers have checked in separately. Beacon 81 is transmitting from the repair bench.", "The dog stops at a case marked 81."}},
     answers={{"Report a missing crew member", "All three people have checked in."}, {"Confirm the accidental activation", "Marine dispatch verifies the test with the technician and cancels the alert."}, {"Identify a second boat", "The transmitter matches the original boat."}},correct=2},
    {name="K9 | The pharmacy courier",brief="A clinic needs a missing temperature-controlled delivery. Trace the courier handoff.",
     leads={{"fuel", "Check the delivery receipt", "inspect", "A receipt lists blue cooler 39. The vehicle broke down near the pumps.", "The scent leads from the broken van to a loading bay."}, {"camera", "Interview the relief driver", "listen", "I handed cooler 39 to the clinic porter at the east entrance. The lobby was locked.", "The dog follows the cart tracks toward Ocean Sound."}, {"store", "Review the clinic inventory", "scan", "The locked receiving fridge holds sealed cooler 39. Its temperature logger is still running.", "Your partner indicates the empty transport cart."}},
     answers={{"Verify handoff with clinic staff", "Clinic staff check the seal and logger, sign for cooler 39 and update the courier."}, {"Report the courier missing", "The relief driver already gave a statement."}, {"Log the cooler as stolen", "The numbered cooler is in receiving."}},correct=1},
    {name="Corner store robbery",brief="An armed robbery suspect fled the store. Check the escape vehicle report.",priority=1,road=false,
     leads={{"store", "Interview the clerk", "listen", "I saw the mask come off beside a red pickup. The driver of the pickup stayed in the cab."}, {"fuel", "Review the forecourt video", "scan", "A person in the same jacket runs past the red pickup and climbs into a gray taxi."}, {"camera", "Check taxi dispatch", "scan", "Cab 18 reported a passenger dropping a marked store cash bag on the back seat."}},
     answers={{"Flag the pickup", "The runner went straight past it."}, {"Trace cab 18's passenger", "The driver provides a drop-off and preserves the bag for evidence."}, {"Arrest the taxi driver", "The driver reported the bag. Nothing links him to the robbery."}},correct=2},
    {name="K9 | Silver alert",brief="An elderly walker missed a check-in. Trace a blue walking stick from Peach Palm.",priority=1,road=false,
     leads={{"palm", "Inspect the front steps", "inspect", "The walking stick has a new rubber foot with a star imprint.", "The dog picks up a scent from the second rubber foot."}, {"north", "Interview the road worker", "listen", "I offered a lift. He wanted the shaded path toward the junction instead.", "Your partner follows the verge away from the traffic."}, {"turn", "Check the shaded bench", "scan", "A confused man is resting here. A blue stick with a star tip leans against the bench.", "The dog sits beside the blue stick."}},
     answers={{"Confirm identity and call medics", "The family confirms his identity and meets the medical crew."}, {"Search the highway lanes", "The worker directed him away from traffic."}, {"Clear without speaking", "The man still needs a welfare check."}},correct=1},
    {name="Runaway boat trailer",brief="An empty boat trailer clipped a bus shelter. Locate the towing vehicle.",priority=1,road=true,
     leads={{"surf", "Inspect the hitch", "inspect", "The loose trailer carries a marina decal and a stamped serial ending in 44."}, {"east", "Review the loading log", "scan", "Two trailers left this morning. Number 44 was assigned to a green pickup."}, {"turn", "Interview the driver", "listen", "The green pickup driver called in a lost trailer. A white van had stopped to help."}},
     answers={{"Trace the white van", "It arrived after the collision."}, {"Report a stolen boat", "The marina rented an empty trailer."}, {"Match the pickup to trailer 44", "The driver and marina confirm the serial. Recovery clears the shelter."}},correct=3},
    {name="The second alarm",brief="A jewelry shop sends a silent alarm while its storefront remains locked.",priority=2,road=false,
     leads={{"store", "Inspect the shop window", "inspect", "A security guard is visible behind the locked door. The shop sign says closed for inventory."}, {"palms", "Check alarm monitoring", "scan", "The activation came from the warehouse pendant, not the counter switch."}, {"camera", "Interview the warehouse foreman", "listen", "One guard fell off a step in storage. He pressed the pendant and is waiting for help."}},
     answers={{"Clear as a test", "Someone actually raised the alarm."}, {"Request medical access to storage", "The foreman opens the service entrance for medics."}, {"Search the front counter", "The alarm came from another building."}},correct=2},
    {name="K9 | The marina locker",brief="A rescue crew reports a stolen life raft. Follow the orange packing cord.",priority=2,road=false,
     leads={{"bend", "Inspect the storage locker", "inspect", "The padlock is intact. A loading slip lists raft 16 for inspection.", "The dog finds orange cord caught on a dolly."}, {"bridge", "Interview the inspector", "listen", "Raft 16 failed inspection. We exchanged it for 61 and left the replacement at the south depot.", "The dog tracks the dolly to the service ramp."}, {"mile", "Check the depot register", "scan", "The south depot logged a new raft against the old serial. Its casing reads 61.", "Your partner indicates a sealed crate beside the register."}},
     answers={{"Report the crew for theft", "The exchange slip accounts for the old raft."}, {"Send out raft 16", "It failed inspection."}, {"Correct the exchange record", "The serviceable raft returns to the crew under its own serial."}},correct=3},
    {name="Noise over the bridge",brief="Multiple drivers heard gunfire as a convoy passed the bridge. Establish the source.",priority=2,road=true,
     leads={{"bridge", "Inspect the shoulder", "inspect", "Several strips of black rubber and metal tire cord lie under the expansion joint."}, {"mile", "Interview the motorist", "listen", "Two bangs came from the back of the lead truck. It pulled over right after the second."}, {"bend", "Check the recovery photos", "scan", "The truck has two burst rear tires. The recovery photos match the fragments at the bridge."}},
     answers={{"Document the tire failures", "The recovery crew retrieves the debris and witnesses confirm the timing."}, {"Identify a shooter", "No witness saw a weapon."}, {"Close with no cleanup", "Metal cord remains in the roadway."}},correct=1},
    {name="The missing register",brief="A food truck owner says someone stole the cash register during a festival.",priority=3,road=false,
     leads={{"sunset", "Interview the owner", "listen", "I left a tablet and a blue money box. Only the box was gone when I returned."}, {"east", "Review the festival log", "scan", "Staff collected blue boxes for overnight storage. Stall 9 is listed twice."}, {"surf", "Check the property desk", "scan", "The second entry for stall 9 has the food truck serial and the owner's signed deposit slip."}},
     answers={{"Search a neighboring stall", "The property desk has a matching serial."}, {"Verify the deposit and release it", "The owner signs the return slip and checks the contents."}, {"List a stolen tablet", "The tablet never left the truck."}},correct=2},
    {name="Wrong exit ambulance",brief="An ambulance is stuck behind a festival closure. Find a clear route to the clinic.",priority=1,road=true,
     leads={{"turn", "Check the closure chart", "scan", "Sunset is sealed for pedestrians. The north road is open as far as Peach Palm."}, {"north", "Interview the marshal", "listen", "I can open the east emergency gate. The west gate is blocked by a stage."}, {"palms", "Inspect the clinic entrance", "inspect", "The east gate has a clear lane to the ambulance bay and a marshal with the release key."}},
     answers={{"Send it to Sunset", "Crowds still occupy that route."}, {"Use the west gate", "A stage blocks the gate."}, {"Arrange an east gate escort", "The marshal clears the lane and the crew confirms arrival."}},correct=3},
    {name="K9 | Bike shop break-in",brief="A bike shop reports a broken window and a missing racing frame. Check the service alley.",priority=2,road=false,
     leads={{"store", "Inspect the display stand", "inspect", "A tag identifies a custom frame numbered 808. A torn canvas cover is caught on the stand.", "The dog follows the canvas scent to a service cart."}, {"fuel", "Review the service camera", "scan", "A cart carrying a covered frame passes the pumps toward Peach Palm. The front wheel is missing.", "The dog finds a piece of matching canvas by the air hose."}, {"palm", "Check the property log", "scan", "A resident found frame 808 under a tarp. The shop owner has the matching build sheet.", "Your partner sits at a covered object by the fence."}},
     answers={{"Recover frame 808 and preserve evidence", "The frame is identified. The window damage remains under investigation."}, {"Accuse the resident", "The resident called in the discovery."}, {"Release the frame without a record", "The item is part of an active case."}},correct=1},
    {name="Taxi panic button",brief="A driver triggered a panic alarm and stopped answering the dispatcher.",priority=1,road=false,
     leads={{"fuel", "Check the last fare", "scan", "The fare ended normally. The next scheduled pickup was on Sunbelt Highway."}, {"camera", "Review the traffic feed", "scan", "Taxi 5 stops at a turnout. The driver steps out holding his chest. Nobody else exits."}, {"north", "Interview the passing nurse", "listen", "I called for a medical crew. He says he pressed the only button he could reach."}},
     answers={{"Issue a passenger alert", "The fare had already ended."}, {"Confirm a medical response", "The ambulance finds the turnout and dispatch holds further fares."}, {"Send another fare", "The driver is being treated."}},correct=2},
    {name="Cash machine dispute",brief="Two customers report short payouts from the same cash machine. Verify the incident times.",priority=3,road=false,
     leads={{"store", "Interview the first customer", "listen", "I asked for eighty dollars. It gave me forty and a receipt for eighty."}, {"fuel", "Check the service ticket", "scan", "The technician counted an extra forty in the reject tray. A second withdrawal failed completely."}, {"camera", "Review the account log", "scan", "The second customer already received a full reversal. The first transaction still shows eighty."}},
     answers={{"Combine both as one theft", "The two accounts have different outcomes."}, {"Close both complaints", "The first customer is still short."}, {"Reconcile the first withdrawal", "The bank logs the extra forty and opens a correction for the first account."}},correct=3},
    {name="K9 | After the fireworks",brief="A service dog bolted after fireworks. The handler needs help locating the blue harness.",priority=2,road=false,
     leads={{"sunset", "Inspect the broken lead", "inspect", "A short piece of blue webbing is missing. The handler gives you the dog's training blanket.", "Your partner takes the scent from the blanket."}, {"bend", "Interview a jogger", "listen", "A dog in a blue vest ran under a picnic table, then followed a person toward the beach path.", "The dog follows a trail to the east."}, {"surf", "Check the beach office", "scan", "A lifeguard has a calm dog in a blue harness. Its tag number matches the handler's paperwork.", "Your partner stops outside the office door."}},
     answers={{"Verify the tag and reunite them", "The handler confirms the tag and brings a replacement lead."}, {"Search the picnic table", "That sighting is older than the lifeguard report."}, {"Send an unverified owner", "The handler is waiting with matching documentation."}},correct=1},
    {name="The road paint spill",brief="A fresh stripe of white paint runs through a junction. Drivers are sliding on the corner.",priority=2,road=true,
     leads={{"turn", "Inspect the road markings", "inspect", "The spill crosses two lanes and continues south. A broken lid reads Aqua White."}, {"east", "Interview the painter", "listen", "My trailer lost a bucket when a strap came loose. The label is in my cab."}, {"surf", "Review the works order", "scan", "The city crew has the matching batch number and a cleanup truck waiting for a lane closure."}},
     answers={{"Reopen the junction", "Drivers are still slipping."}, {"Arrange a closure for cleanup", "The crew contains the paint and checks the surface before reopening."}, {"Record an oil spill", "The lid and batch identify paint."}},correct=2},
    {name="Fishing charter overdue",brief="A charter boat missed its return window. Confirm the last safe landing.",priority=1,road=false,
     leads={{"bridge", "Interview the booking agent", "listen", "Six people left aboard Sea Finch. They called about engine trouble before the rain."}, {"bend", "Check the marina radio", "scan", "Sea Finch reported taking a tow to the sheltered landing west of the highway."}, {"mile", "Read the landing sheet", "scan", "Five passengers and one captain signed in under Sea Finch. The tow operator confirms all six."}},
     answers={{"Confirm all six and cancel the alert", "Marine dispatch closes the overdue notice after checking the names."}, {"Report one missing", "The captain is the sixth person."}, {"Search the departure pier", "The tow went to another landing."}},correct=1},
    {name="Stolen utility uniforms",brief="A resident reports a suspicious utility crew collecting cash at front doors.",priority=2,road=false,
     leads={{"palm", "Take a resident statement", "listen", "The visitors wore green shirts and handed me a slip asking for payment in cash."}, {"palms", "Check the utility roster", "scan", "The utility has no crews here today. Two green shirts went missing from a contractor van."}, {"store", "Review a shop recording", "scan", "The visitors exchanged the shirts for jackets and discarded a stack of matching payment slips."}},
     answers={{"Confirm legitimate billing", "The utility has no work order."}, {"Accuse the contractor", "The contractor reported the uniforms missing."}, {"Preserve slips and issue a fraud alert", "The case links the visits and the utility contacts affected households."}},correct=3},
    {name="K9 | Search at low tide",brief="A beach patrol found a child's shoes near the water. Trace a striped towel.",priority=1,road=false,
     leads={{"east", "Inspect the beach bag", "inspect", "The bag contains a camp wristband and a card marked Group B.", "The dog takes scent from a dry corner of the towel."}, {"surf", "Interview the instructor", "listen", "Group B left for shelter during the storm. One camper walked ahead to find a restroom.", "Your partner tracks inland to the footpath."}, {"sunset", "Verify the shelter roll", "scan", "The restroom attendant brought a camper to the office. The wristband matches Group B.", "The dog stops at the office steps."}},
     answers={{"Close on the shoes alone", "Shoes do not establish welfare."}, {"Confirm identity and update beach patrol", "The instructor confirms the child and recounts the group."}, {"Search offshore only", "The instructor and attendant place the child inland."}},correct=2},
    {name="Bus lane collision",brief="A cyclist and a city bus disagree about a collision at a temporary stop.",priority=2,road=true,
     leads={{"north", "Interview the cyclist", "listen", "I swerved around a stack of cones. I heard a bang but never felt the bus touch me."}, {"turn", "Inspect the bus panels", "inspect", "There is no new damage on the bus. The bike basket has a streak of orange plastic."}, {"camera", "Review the bus recording", "scan", "The front basket catches a cone as the stationary bus opens its doors."}},
     answers={{"Report a moving bus strike", "The bus was stopped."}, {"Ignore the misplaced cones", "The obstruction remains beside the lane."}, {"Document contact with the cones", "The rider gives a statement and the road crew moves the stack."}},correct=3},
    {name="Two fire alarms",brief="A motel alarm and a kitchen fire call share one address. Identify which wing needs help.",priority=1,road=false,
     leads={{"fuel", "Interview the night manager", "listen", "The north kitchen called first. The south wing alarm repeated a few seconds later."}, {"palms", "Inspect the alarm display", "inspect", "The panel identifies smoke in north kitchen two. The south detector shows a relay signal."}, {"palm", "Check the evacuation roll", "scan", "All guests are outside. One north kitchen employee is still unaccounted for."}},
     answers={{"Relay north kitchen and missing staff", "Fire command confirms the employee location and updates the assembly point."}, {"Report a clear building", "One employee is still missing."}, {"Send everyone to the south wing", "That alarm was relayed from the north."}},correct=1},
    {name="K9 | Camera bag switch",brief="Two black camera bags were exchanged at a roadside stop. Check the luggage tags.",priority=3,road=false,
     leads={{"mile", "Inspect the tag stub", "inspect", "The photographer has tag 730 and a case containing a survey meter.", "The dog follows the strap scent toward the waiting area."}, {"bridge", "Interview the shuttle driver", "listen", "A survey crew got off with a black bag. Their ticket ended in 703.", "The dog finds the missing half of a luggage tag."}, {"bend", "Check the survey office", "scan", "The crew has a camera with serial 55 and a bag marked 730. The photographer registered serial 55.", "Your partner indicates the bag beneath the counter."}},
     answers={{"Charge the shuttle driver", "There is no evidence of deliberate removal."}, {"Verify both serials and exchange bags", "Both owners sign for the correct equipment."}, {"Keep the survey meter", "Its owner has a matching equipment register."}},correct=2},
    {name="Midnight tow dispute",brief="An occupied car was lifted outside a closed business. Review the removal order.",priority=2,road=true,
     leads={{"store", "Interview the passenger", "listen", "I was asleep in the rear seat when the truck started to lift us. The driver stopped when I shouted."}, {"camera", "Review the property recording", "scan", "The truck came at 23:41. Signs allow customer parking through midnight."}, {"fuel", "Check the tow authority", "scan", "The signed order applies after midnight and lists an unoccupied vehicle only."}},
     answers={{"Approve the tow", "The time and occupancy conflict with the order."}, {"Report a stolen tow truck", "The operator is registered."}, {"Document the early pickup", "The vehicle is put down and the property manager receives the incident record."}},correct=3},
    {name="Courthouse witness overdue",brief="A witness missed a hearing after reporting a vehicle breakdown. Check the pickup trail.",priority=1,road=false,
     leads={{"sunset", "Interview the transport officer", "listen", "The witness called from a white courtesy van. A second officer arranged a replacement."}, {"turn", "Review the transfer sheet", "scan", "The replacement van took the witness to the annex. The court calendar still lists the main building."}, {"north", "Verify the annex roster", "scan", "The annex deputy has checked the witness in under the correct case number."}},
     answers={{"Confirm the location with court staff", "The clerk updates the hearing location and the witness meets the deputy."}, {"Report a disappearance", "The annex deputy verified the witness."}, {"Issue a van theft alert", "Both vans are recorded on the transfer sheet."}},correct=1},
    {name="K9 | The abandoned stroller",brief="A stroller was found near a highway turnout. Trace the family using the stroller tag.",priority=1,road=false,
     leads={{"mile", "Inspect the stroller", "inspect", "A rental tag lists a shuttle reservation for two adults and an infant. The carrier is detached.", "The dog takes a scent from the handle cover."}, {"bridge", "Interview the shuttle attendant", "listen", "I carried their folded bags aboard. A parent had the baby in a detachable carrier.", "The dog follows the path to the boarding point."}, {"turn", "Verify the passenger list", "scan", "A driver confirms both adults and a baby arrived at the junction. They reported the rental left behind.", "Your partner indicates the family's waiting bench."}},
     answers={{"Close without contacting anyone", "The rental alone cannot confirm welfare."}, {"Search the empty stroller again", "The carrier went onto the shuttle."}, {"Verify family welfare and return rental", "The parents confirm everyone is safe and arrange recovery of the stroller."}},correct=3},
    {name="Crosswalk power failure",brief="Pedestrians have a walk signal while turning traffic has a green light. Check the fault report.",priority=1,road=true,
     leads={{"palm", "Check the pedestrian signal", "scan", "The walk symbol stays on even after the audible countdown ends."}, {"north", "Interview the crossing officer", "listen", "Turning cars have a normal green cycle. I stopped the crossing after a near miss."}, {"camera", "Review maintenance telemetry", "scan", "The pedestrian display is stuck on. The road crew can isolate it once the crossing is covered."}},
     answers={{"Wave both streams through", "The indications conflict."}, {"Arrange crossing protection and repair", "The crossing officer holds pedestrians while the crew restores the signal."}, {"Log a speeding offense", "There is no speed measurement."}},correct=2},
    {name="The rooftop flare",brief="A red flare appeared above a waterfront building. A security guard cannot reach the roof team.",priority=1,road=false,
     leads={{"bend", "Interview the guard", "listen", "Two contractors signed out harnesses. Their lift stopped halfway down during the outage."}, {"surf", "Check the contractor radio", "scan", "Both workers answer from the suspended platform. The backup controls are unresponsive."}, {"east", "Inspect the rescue access map", "inspect", "The east service road reaches the lift base. The west entrance is blocked by construction."}},
     answers={{"Mark a fireworks complaint", "The workers confirmed a distress signal."}, {"Direct rescue west", "The construction fence blocks access."}, {"Relay the east access route", "Fire rescue reaches the lift and accounts for both workers."}},correct=3},
    {name="K9 | The auction van",brief="A shelter van bought at auction still has a locked equipment box inside. Trace the former unit.",priority=2,road=false,
     leads={{"fuel", "Inspect the inventory plate", "inspect", "The box is marked Animal Services, unit 12. The sale sheet excludes radio equipment.", "Your partner indicates the rubber mat beside the empty mounting rack."}, {"camera", "Check the auction log", "scan", "Unit 12 was sold as a bare van. A radio technician signed for two sets, but the manifest lists three.", "The dog finds a carrying strap beneath a storage cart."}, {"store", "Interview the equipment clerk", "listen", "The clerk has a key and opens the box in your presence. The third radio matches the manifest.", "Your partner settles beside the open box."}},
     answers={{"Record the radio return", "The clerk signs for the remaining equipment and releases the van."}, {"Seize the buyer's vehicle", "The sale is valid."}, {"Leave the radio with the buyer", "The manifest excludes the radio."}},correct=1},
    {name="Stalled convoy",brief="A charity convoy is blocking the highway after the lead vehicle broke down.",priority=2,road=true,
     leads={{"bridge", "Inspect the shoulder", "inspect", "The lead van is stationary. The trailers behind it extend into a live lane."}, {"mile", "Interview the coordinator", "listen", "A signed detour runs through the junction. The beach road has a trailer restriction."}, {"turn", "Check the route permit", "scan", "The permit allows trailers on the signed detour and lists a recovery contact for the van."}},
     answers={{"Send trailers down the beach road", "Trailers are restricted there."}, {"Split the convoy and recover the van", "The coordinator uses the permitted detour and recovery clears the shoulder."}, {"Leave all vehicles in place", "The live lane remains blocked."}},correct=2},
    {name="Counterfeit charity badges",brief="Two people using the same charity badge number were seen collecting donations.",priority=3,road=false,
     leads={{"palms", "Interview the organizer", "listen", "Volunteer 24 has a blue badge and a sealed collection tin. Our fundraiser ends at noon."}, {"palm", "Inspect the receipt book", "inspect", "A receipt dated 15:20 bears number 24 but names a different fund and a private account."}, {"store", "Review the doorway video", "scan", "The afternoon collector wears a paper copy. The registered volunteer returned the blue badge at 11:55."}},
     answers={{"Name the registered volunteer", "The original badge was already returned."}, {"Confirm the afternoon fundraiser", "The event ended at noon."}, {"Document suspected impersonation", "The organizer verifies the mismatch and preserves the receipts for investigators."}},correct=3},
    {name="K9 | Flooded campsite",brief="Campers evacuated rising water. One tent number is absent from the evacuation list.",priority=1,road=false,
     leads={{"bend", "Check the campsite register", "scan", "Tent 8 had two guests and a red canoe. Their vehicle remains parked by the gate.", "The dog follows a trail away from the flooded path."}, {"sunset", "Interview the evacuation driver", "listen", "I took two campers from tent 8 to the church shelter. They boarded under the group name Rivera.", "Your partner finds a red life jacket by the bus stop."}, {"east", "Compare the shelter roster", "scan", "The Rivera group includes both names from tent 8. A counselor can confirm them in person.", "The dog stops at the shelter desk."}},
     answers={{"Report a missing canoeist", "The register lists a canoe but no launch."}, {"Verify both guests with the counselor", "Both guests check in and the evacuation list is corrected."}, {"Close on the group name alone", "Two people still need individual confirmation."}},correct=2},
    {name="Damaged patrol car",brief="An unattended patrol unit has a dented door. Determine which vehicle made contact.",priority=2,road=true,
     leads={{"turn", "Inspect the patrol door", "inspect", "The dent is high on the door and holds a strip of yellow reflective tape."}, {"north", "Interview a delivery driver", "listen", "My white van passed before the dent appeared. A yellow maintenance truck reversed beside the unit."}, {"camera", "Review the traffic image", "scan", "A raised service step touches the door as truck 32 backs up. Its step is missing yellow tape."}},
     answers={{"Document contact with truck 32", "Fleet services receives the image and both drivers exchange reports."}, {"Cite the white van", "It left before the contact."}, {"Report intentional vandalism", "The recording shows a reversing incident."}},correct=1},
    {name="The last ferry",brief="A ferry passenger says a traveling companion disappeared before the last crossing.",priority=2,road=false,
     leads={{"surf", "Interview the passenger", "listen", "We had tickets for the same crossing. My friend went to the kiosk to change a bicycle reservation."}, {"east", "Check the ticket history", "scan", "One ticket was exchanged for a bicycle shuttle after the ferry rack filled up."}, {"bridge", "Verify the shuttle arrival", "scan", "The driver locates the cyclist at the terminal. The cyclist asks to call the reporting passenger."}},
     answers={{"Report a passenger overboard", "The ticket was exchanged before boarding."}, {"Start a bicycle theft report", "The owner still has the bicycle."}, {"Confirm welfare and reconnect them", "The cyclist calls back and both travelers agree on a meeting point."}},correct=3},
{name="False blue lights",brief="A driver reports an unmarked car making stops.",priority=1,road=true,ref="B17",result="Private sedan. No police assignment. Left lamp damage on file.",leads={{"surf", "Check the evidence", "inspect", "A dashcam shows plate B17 and a blue light on the dash."}, {"east", "Interview witness", "listen", "Officer, I asked for a badge. He took off before I could read it."}, {"turn", "Verify the report", "scan", "The car passes the junction with a cracked left lamp."}},answers={{"Alert units to B17", "Private sedan. No police assignment. Left lamp damage on file."}, {"Clear as a patrol unit", "Recheck B17 in Police Records. The car passes the junction with a cracked left lamp."}, {"Flag a marked cruiser", "Recheck B17 in Police Records. The car passes the junction with a cracked left lamp."}},correct=1},
{name="Cold storage",brief="A transplant courier lost a temperature controlled box.",priority=1,road=false,ref="M42",result="Transfer accepted by hospital courier 8 at 14:06.",leads={{"fuel", "Check the evidence", "inspect", "A receipt lists medical seal M42."}, {"store", "Interview witness", "listen", "Officer, I left the box on the counter when I paid for gas."}, {"camera", "Verify the report", "scan", "The shop camera shows a second courier scanning M42."}},answers={{"Report a theft", "Recheck M42 in Police Records. The shop camera shows a second courier scanning M42."}, {"Confirm the second courier", "Transfer accepted by hospital courier 8 at 14:06."}, {"Send a beach search team", "Recheck M42 in Police Records. The shop camera shows a second courier scanning M42."}},correct=2},
{name="Wrong way van",brief="Two callers report a van against traffic.",priority=2,road=true,ref="V26",result="Utility van assigned to the signed lane closure.",leads={{"north", "Check the evidence", "inspect", "A still shows van V26 facing south in a northbound lane."}, {"turn", "Interview witness", "listen", "Officer, The van backed up when it saw the cones. I followed the detour."}, {"east", "Verify the report", "scan", "An overhead view shows a flagger alternating traffic."}},answers={{"Issue a pursuit alert", "Recheck V26 in Police Records. An overhead view shows a flagger alternating traffic."}, {"Report a missing driver", "Recheck V26 in Police Records. An overhead view shows a flagger alternating traffic."}, {"Confirm controlled traffic", "Utility van assigned to the signed lane closure."}},correct=3},
{name="Silent panic button",brief="A clerk triggered a distress alarm at closing time.",priority=1,road=false,ref="P9",result="Active duress signal. No cancellation received.",leads={{"store", "Check the evidence", "inspect", "The alarm panel identifies portable button P9."}, {"camera", "Interview witness", "listen", "Officer, I was unloading when two men blocked the back door. I got out."}, {"fuel", "Verify the report", "scan", "The recording shows both men still at the rear entrance."}},answers={{"Send backup to the rear", "Active duress signal. No cancellation received."}, {"Clear as a drill", "Recheck P9 in Police Records. The recording shows both men still at the rear entrance."}, {"Check a highway crash", "Recheck P9 in Police Records. The recording shows both men still at the rear entrance."}},correct=1},
{name="Evidence seal",brief="A sealed bag arrived with the wrong barcode.",priority=2,road=false,ref="E31",result="Supervisor approved replacement at 09:40. Inner seal 720.",leads={{"sunset", "Check the evidence", "inspect", "Outer bag E31 contains a second intact seal."}, {"bend", "Interview witness", "listen", "Officer, I replaced a wet outer bag. My supervisor signed the change."}, {"surf", "Verify the report", "scan", "The intake photo shows the same inner serial before repacking."}},answers={{"Report lost contents", "Recheck E31 in Police Records. The intake photo shows the same inner serial before repacking."}, {"Document the authorized reseal", "Supervisor approved replacement at 09:40. Inner seal 720."}, {"Discard the bag", "Recheck E31 in Police Records. The intake photo shows the same inner serial before repacking."}},correct=2},
{name="Harbor flare",brief="A red flare was spotted off the bridge.",priority=1,road=false,ref="L8",result="Two aboard. No radio contact since departure.",leads={{"bridge", "Check the evidence", "inspect", "A dock log shows launch L8 overdue by two hours."}, {"mile", "Interview witness", "listen", "Officer, I saw a red streak south of the bridge, then a white flash."}, {"bend", "Verify the report", "scan", "A camera catches a stranded skiff flashing a lamp south of the span."}},answers={{"Search north", "Recheck L8 in Police Records. A camera catches a stranded skiff flashing a lamp south of the span."}, {"Clear as fireworks", "Recheck L8 in Police Records. A camera catches a stranded skiff flashing a lamp south of the span."}, {"Send marine rescue south", "Two aboard. No radio contact since departure."}},correct=3},
{name="Fake parking fines",brief="Visitors found unusual tickets on their windshields.",priority=2,road=false,ref="407",result="Badge retired. No tickets issued under this number today.",leads={{"palm", "Check the evidence", "inspect", "Each ticket carries badge number 407."}, {"palms", "Interview witness", "listen", "Officer, He wore a green vest and asked me to pay him in cash."}, {"store", "Verify the report", "scan", "Three tickets show the same serial and different cars."}},answers={{"Refer suspected fraud", "Badge retired. No tickets issued under this number today."}, {"Confirm valid fines", "Recheck 407 in Police Records. Three tickets show the same serial and different cars."}, {"Tow all three vehicles", "Recheck 407 in Police Records. Three tickets show the same serial and different cars."}},correct=1},
{name="K9 - Runaway pup",brief="A service dog bolted after a collision.",priority=2,road=false,ref="D15",result="Registered assistance dog. Handler waiting at medical tent.",leads={{"turn", "Check the evidence", "inspect", "A torn leash bears tag D15.", "Your dog marks the last known location."}, {"north", "Interview witness", "listen", "Officer, I saw a dog in a red harness heading toward the palms.", "The trail leads toward the witness."}, {"palm", "Verify the report", "scan", "A shopkeeper has secured a red harness dog with the matching chip.", "The scent ends at the recovery point."}},answers={{"Report an aggressive stray", "Recheck D15 in Police Records. A shopkeeper has secured a red harness dog with the matching chip."}, {"Arrange a verified reunion", "Registered assistance dog. Handler waiting at medical tent."}, {"Continue a highway search", "Recheck D15 in Police Records. A shopkeeper has secured a red harness dog with the matching chip."}},correct=2},
{name="Roadside spill",brief="A tanker left a spreading puddle near the pumps.",priority=1,road=true,ref="T64",result="Hazardous cargo listed. Fire response requested.",leads={{"fuel", "Check the evidence", "inspect", "The tanker marking reads T64. A trail leads east."}, {"camera", "Interview witness", "listen", "Officer, I saw liquid coming from the rear valve. The driver pulled over."}, {"north", "Verify the report", "scan", "The driver confirms a cargo leak and has stopped traffic."}},answers={{"Reopen both lanes", "Recheck T64 in Police Records. The driver confirms a cargo leak and has stopped traffic."}, {"Log rainwater", "Recheck T64 in Police Records. The driver confirms a cargo leak and has stopped traffic."}, {"Keep closure and request fire", "Hazardous cargo listed. Fire response requested."}},correct=3},
{name="Lost badge",brief="A visitor turned in a shield found on the beach.",priority=2,road=false,ref="219",result="Issued shield has a plain pin. Studio replica reported lost.",leads={{"surf", "Check the evidence", "inspect", "The shield reads 219 with a tiny star under the pin."}, {"sunset", "Interview witness", "listen", "Officer, I found it next to a folding chair and a film script."}, {"bend", "Verify the report", "scan", "The reverse carries a studio inventory stamp."}},answers={{"Log a studio prop", "Issued shield has a plain pin. Studio replica reported lost."}, {"Report an officer missing", "Recheck 219 in Police Records. The reverse carries a studio inventory stamp."}, {"Return it as a duty badge", "Recheck 219 in Police Records. The reverse carries a studio inventory stamp."}},correct=1},
{name="Night pickup",brief="Two drivers arrived for the same passenger.",priority=2,road=true,ref="R12",result="Active booking. First vehicle removed from service yesterday.",leads={{"store", "Check the evidence", "inspect", "The booking screen lists car R12 and a four digit pickup code."}, {"fuel", "Interview witness", "listen", "Officer, The first driver knew my name but gave the wrong code."}, {"palms", "Verify the report", "scan", "The second car matches the booking and its driver confirms the code."}},answers={{"Clear both drivers", "Recheck R12 in Police Records. The second car matches the booking and its driver confirms the code."}, {"Flag the first pickup", "Active booking. First vehicle removed from service yesterday."}, {"Report the passenger missing", "Recheck R12 in Police Records. The second car matches the booking and its driver confirms the code."}},correct=2},
{name="K9 - Empty cooler",brief="A search team found an abandoned cooler near a missing diver's truck.",priority=2,road=false,ref="S88",result="Dive group checked everyone ashore at 16:10.",leads={{"mile", "Check the evidence", "inspect", "A dive permit inside reads S88.", "Your dog marks the last known location."}, {"bridge", "Interview witness", "listen", "Officer, I brought him back early. He left his cooler when we moved the gear.", "The trail leads toward the witness."}, {"surf", "Verify the report", "scan", "The diver answers a video call from home and confirms his permit number.", "The scent ends at the recovery point."}},answers={{"Search offshore", "Recheck S88 in Police Records. The diver answers a video call from home and confirms his permit number."}, {"Report stolen equipment", "Recheck S88 in Police Records. The diver answers a video call from home and confirms his permit number."}, {"Confirm welfare and close", "Dive group checked everyone ashore at 16:10."}},correct=3},
}

local function log(s) vise.log("CaseDispatch: "..tostring(s)) end
local function call(name,sig,...)
    local ok,a,b,c=pcall(vise.native.call,name,sig,...)
    if ok then return a,b,c end
    log(a)
    return nil
end
-- The shared inbox handles all popups. No native bottom-screen hints.
local function hint(title,body,silent)
    local message={title=title,text=body,seconds=5.5,silent=silent}
    if vise.events and vise.events.emit then
        pcall(vise.events.emit,"patrol:prompt",message)
    end
end
if vise.events and vise.events.emit then
    pcall(vise.events.emit,"patrol:prompt",{ready=true,source="CaseDispatch"})
end
local function player()
    local p=call("PLAYER::PLAYER_PED_ID","->h")
    if p and vise.native.handle_valid(p) then return p end
    return nil
end

function Desk.start(bridge)
    local page=bridge:add_menu("case_dispatch","Case Dispatch","Choose a file. Follow GPS and press 8 on foot at each stop. Return here to file your finding.")
    local active=nil
    local step=1
    local solved={}
    local completed=0
    local arrived=false
    local elapsed=0
    local abandon=nil
    local speech=true
    local audio=nil
    local motion=true
    local pose=vise.anim and vise.anim.pose
    local gesture=nil
    local last="Choose a case below or request a new call."
    local nav=require("world_nav")
    local tracker=nav.BlipTracker.new()
    local progress={}
    local marker,marked,heading,metres
    local resume=false
    local radius=40
    local function save()
        if not vise.storage then return end
        local parts={tostring(active or 0)}
        for i=1,#cases do
            table.insert(parts,tostring(progress[i] or 1))
            table.insert(parts,if solved[i] then "1" else "0")
        end
        local ok,out=pcall(vise.storage.set,"case_routes",table.concat(parts,","))
        if not ok or not out then log("Save unavailable") end
    end
    if vise.storage then
        local ok,value=pcall(vise.storage.get,"case_routes")
        if ok and type(value)=="string" then
            local parts=string.split(value,",")
            -- Older saves contain six, twelve, twenty-five or thirty progress/solved pairs. New cases start unopened.
            if #parts==13 or #parts==25 or #parts==51 or #parts==61 or #parts==121 or #parts==1+2*#cases then
                local savedCount=(#parts-1)/2
                for i=1,savedCount do
                    progress[i]=math.clamp(math.floor(tonumber(parts[i*2]) or 1),1,4)
                    if parts[2*i+1]=="1" then solved[i]=true;completed+=1 end
                end
                local id=tonumber(parts[1])
                if id and id<=savedCount and cases[id] then active=id;step=progress[id];resume=step<=3 end
            end
        end
    end
    local function clearRoute()
        tracker:cleanup()
        marker=nil;marked=nil;metres=nil;heading=nil;resume=false
    end
    local function stopAudio()
        if audio then pcall(vise.audio.stop,audio);audio=nil end
    end
    local function speak(id)
        stopAudio()
        if speech and vise.audio and vise.audio.play_at and vise.audio.stop then
            -- Negative IDs are radio events. Existing clips 26 through 30 stay in place.
            local track=if id<0 then -id elseif id>25 then id+5 else id
            local ok,v=pcall(vise.audio.play_at,"CaseRadio/call"..track..".wav",0,0,0,{volume=0.65})
            if ok then audio=v end
            if not ok or not v then log("Briefing audio unavailable") end
        end
    end
    local radio=bridge:add_menu("patrol_channel","Patrol Dispatch","Unit 2-14 | Manual by default. Dispatch for Case Dispatch only.")
    local priority={[1]=1,[3]=1,[12]=1,[13]=1,[15]=2,[16]=2,[18]=1,[19]=1,[21]=1,[22]=1,[24]=2,[26]=1,[27]=1,[28]=2,[29]=1,[30]=2}
    local filters={"All calls","Priority 1","K9 calls","Road incidents","Calls 31-60","New calls 61-72"}
    local road={[1]=true,[2]=true,[5]=true,[10]=true,[15]=true,[19]=true,[21]=true,[24]=true,[26]=true,[28]=true}
    for i,c in ipairs(cases) do
        if c.priority then priority[i]=c.priority end
        if c.road then road[i]=true end
    end
    local history,queue={},{}
    local auto,filter,delay,age=false,1,20,0
    local lastOffer=nil
    local function label(i)
        return "P"..(priority[i] or 3).." | "..cases[i].name
    end
    local function refresh()
        radio:set_label("request",if active and step==4 then "Report due | "..cases[active].name elseif active then "Current | "..cases[active].name elseif queue[1] then "Offered | "..label(queue[1]) else "Request assignment")
        radio:set_label("filter","Channel | "..filters[filter])
        radio:set_label("next",if queue[2] then "Queued | "..label(queue[2]) else "Add a second call")
        radio:set_label("respond",if active and step==4 then "Open Case Dispatch to file" elseif active then "Restore case GPS" elseif queue[1] then "Accept | "..label(queue[1]) else "Accept next offer")
        for i=1,6 do
            local r=history[i]
            radio:set_label("msg"..i,if r then r.text else "Radio log "..i)
        end
    end
    local function record(text,id)
        table.insert(history,1,{text=text,id=id})
        if #history>6 then table.remove(history) end
        refresh()
    end
    local draw=nil
    local function offer()
        age=0;delay=0
        local id=queue[1]
        if id and not active then
            lastOffer=id
            record("Dispatch | "..label(id),id)
            hint(label(id),"Right bracket accepts. Backslash declines. "..cases[id].brief,draw~=nil)
            speak(id)
        end
        refresh()
    end
    local function enqueue()
        if #queue>=2 then hint("Dispatch","Queue full. Accept or decline the current call.");return end
        local pool,best={},100
        for i,c in ipairs(cases) do
            if i~=active and not table.find(queue,i) and (filter==1 or (filter==2 and priority[i]==1)
                or (filter==3 and string.sub(c.name,1,2)=="K9") or (filter==4 and road[i]) or (filter==5 and i>30 and i<=60) or (filter==6 and i>60)) then
                local rank=(priority[i] or 3)+(if solved[i] then 10 else 0)+(if lastOffer==i then 16 else 0)
                if rank<best then pool={};best=rank end
                if rank==best then table.insert(pool,i) end
            end
        end
        if #pool==0 then return end
        local id=pool[math.random(#pool)]
        table.insert(queue,id)
        if #queue==2 and (priority[id] or 3)<(priority[queue[1]] or 3) then queue[1],queue[2]=queue[2],queue[1] end
        if not active and queue[1]==id then offer() else refresh() end
    end
    local function endCall(text,id)
        age=0;delay=if queue[1] then 6 else 45
        record(text,id);speak(id)
    end
    local function radioTick(dt)
        if active then return end
        if delay>0 then
            delay-=dt
            if delay<=0 and queue[1] then offer() end
        end
        if queue[1] then
            if delay>0 then return end
            local old=age;age+=dt
            if old<15 and age>=15 then hint("Dispatch repeat",label(queue[1]).." | 15 seconds to respond.",draw~=nil);speak(queue[1]) end
            if age>=30 then
                local id=table.remove(queue,1)
                stopAudio();record("Reassigned | "..cases[id].name,id)
                hint("Dispatch","Another unit took "..cases[id].name)
                age=0;delay=if queue[1] then 0 else 45
                if queue[1] then offer() end
            end
        elseif auto and delay<=0 and player() then enqueue() end
    end

    -- Brief, additive moves. Never clear tasks or move the suspect. TTL also
    -- releases the offsets if the game suspends the script before cleanup.
    local function relax()
        if gesture then pcall(pose.clear,gesture.ped);gesture=nil end
    end
    local function begin(p,kind)
        relax()
        if not motion or not pose or not pose.is_available or not pose.is_available() then return end
        if call("WEAPON::IS_PED_ARMED","h,i32->b",p,4)~=false then return end
        if (call("ENTITY::GET_ENTITY_SPEED","h->f32",p) or 1)>.55 then return end
        gesture={ped=p,kind=kind,t=0,check=0}
    end
    local function animate(dt)
        local g=gesture
        if not g then return end
        g.t+=dt
        if g.t>=2.4 then relax();return end
        if g.t>=g.check then
            g.check=g.t+0.12
            if g.ped~=player() or call("PED::IS_PED_ON_FOOT","h->b",g.ped)~=true
                or (call("ENTITY::GET_ENTITY_SPEED","h->f32",g.ped) or 1)>.8
                or call("WEAPON::IS_PED_ARMED","h,i32->b",g.ped,4)~=false then relax();return end
        end
        local u=g.t/2.4
        local ease=math.sin(math.pi*u)^2
        local pitch,yaw=0,0
        if g.kind=="inspect" then pitch=19*ease;yaw=6*ease*math.sin(2*math.pi*u)
        elseif g.kind=="listen" then pitch=8*ease*math.sin(4*math.pi*u);yaw=3*ease
        else yaw=31*math.sin(2*math.pi*u)*math.sin(math.pi*u) end
        local function offset(bone,amount)
            local a,b=math.rad(pitch*amount)/2,math.rad(yaw*amount)/2
            local ca,sa,cb,sb=math.cos(a),math.sin(a),math.cos(b),math.sin(b)
            return pose.set(g.ped,bone,{rot={x=sa*cb,y=sa*sb,z=ca*sb,w=ca*cb},weight=1,additive=true,ttl=175})
        end
        if not offset("skel_head",.72) or not offset("skel_spine3",.28) then
            log("Pose unavailable. Disabling case movements.");motion=false;relax()
        end
    end
    local function lead() return active and cases[active].leads[step] end
    local function route()
        local l=lead()
        if not l then clearRoute();return end
        local dst=sites[l[1]]
        if marked~=l then clearRoute() end
        resume=false
        if not marker then
            marker=tracker:add_coord_blip(dst[2],dst[3],dst[4],{color=nav.COLORS.YELLOW,scale=1.25})
        end
        marked=l
        local routed=tracker:start_gps_route(3,dst[2],dst[3],dst[4],{color=nav.COLORS.YELLOW})
        if not routed then
            call("HUD::_SET_NEW_WAYPOINT_AT_COORD","f32,f32,f32,i32->",dst[2],dst[3],dst[4],0)
        end
        log("Minimap "..dst[1].." / blip "..tostring(marker).." / GPS "..tostring(routed))
    end
    local function distance(p)
        local l=lead()
        if not l or not p then return nil end
        local x,y=call("ENTITY::GET_ENTITY_COORDS","h,b->v3",p,true)
        if type(x)~="number" or type(y)~="number" then return nil end
        local dst=sites[l[1]]
        local dx,dy=dst[2]-x,dst[3]-y
        heading=({"N","NE","E","SE","S","SW","W","NW"})[1+(math.floor(math.atan2(dx,dy)*4/math.pi+.5)%8)]
        metres=math.sqrt(dx*dx+dy*dy)
        return metres
    end
    local function range()
        if not metres then return "" end
        if metres<=radius then return "  |  On scene" end
        return "  |  "..math.floor(metres).." m "..heading
    end
    local function gpsLabel()
        if lead() then page:set_label("call","GPS "..step.."/3 - "..sites[lead()[1]][1]..range()) end
    end
    local fileCount=24
    local fileBase=math.floor(((active or 1)-1)/fileCount)*fileCount
    local function update()
        local c=active and cases[active]
        local l=lead()
        page:set_label("call",if not c then "Request a new call  |  "..completed.."/"..#cases.." filed" elseif l then "GPS  "..step.."/3  -  "..sites[l[1]][1] else "Report  -  "..c.name)
        -- The installed menu bridge serializes the description with the page.
        page.description=if c then c.name.."  |  "..c.brief else last
        gpsLabel()
        page:set_label("work",if l then "[8]  "..l[2] elseif c then "Select your finding below" else "Last report / instructions")
        for i=1,3 do
            page:set_label("note"..i,if c and i<step then "Review  -  "..c.leads[i][2] else "Evidence "..i.."  -  pending")
            page._items_by_id["note"..i].description=if c and i<step then c.leads[i][4] else "Visit the scene to unlock this lead."
            page:set_label("answer"..i,if c and not l then c.answers[i][1] else "Finding "..i.."  -  finish inquiries first")
        end
        page:set_label("book","Calls "..(fileBase+1).."-"..(fileBase+24).."  |  Next page")
        for slot=1,fileCount do
            local i=fileBase+slot
            local entry=cases[i]
            local key="file"..slot
            local state=if i==active then "On call" elseif (progress[i] or 1)>1 then "Resume" elseif solved[i] then "Filed" else "Open"
            page:set_label(key,i.."  "..state.."  -  "..entry.name)
            page._items_by_id[key].description=entry.brief
        end
        page:set_label("cancel",if abandon then "Confirm stand down" else "Stand down")
    end
    local function status()
        if not active then hint("Case Dispatch",last);return end
        local l=lead()
        if not l then hint(cases[active].name,"Review the three clues and choose a finding in Case Dispatch.");return end
        route()
        distance(player());gpsLabel()
        hint(cases[active].name,sites[l[1]][1]..range().." - Follow the yellow marker. Press 8 on foot.")
    end
    local function start(i)
        if active==i then status();return end
        if not player() then hint("Case Dispatch","Enter free roam first.");return end
        stopAudio();relax()
        local viaRadio=queue[1]==i
        local idx=table.find(queue,i)
        if idx then table.remove(queue,idx) end
        active=i;step=progress[i] or 1;arrived=false;abandon=nil
        save()
        route();update()
        if step==4 then
            record("Report due | "..cases[i].name,i)
        else
            record("En route | "..cases[i].name,-26)
            if viaRadio then speak(-26) end
        end
        if step>1 then
            hint(cases[i].name,if lead() then "Resumed. Follow the yellow marker to "..sites[lead()[1]][1] else "Review the clues and file a finding.")
            return
        end
        hint(cases[i].name,cases[i].brief.." GPS set. Press 8 on foot at the scene.")
        if not viaRadio then speak(i) end
    end
    local voices=false
    local function statement(i,k)
        if voices and i and i>=61 and k==2 and vise.audio and vise.audio.play_at and vise.audio.stop then
            stopAudio()
            local ok,v=pcall(vise.audio.play_at,"CaseRadio/witness"..i..".wav",0,0,0,{volume=.87})
            if ok then audio=v end
        end
    end
    local records=bridge:add_menu("police_records","Police Records","Check the active case after collecting the first clue. Files 61-72.")
    local function checkRecord()
        local c=active and cases[active]
        if not c or not c.ref or step<2 then hint("Police Records","Collect the first clue in files 61-72.");return end
        records.description=c.ref.." | "..c.result
        records:set_label("last","Last return  |  "..c.ref)
        records._items_by_id["last"].description=c.result
        hint("Records | "..c.ref,c.result)
    end
    records:add_action("check","Run plate or ID","Look up the identifier from the first scene.",checkRecord)
    page:add_action("check","Police Records  |  Run plate or ID","Files 61-72. Collect the first clue, then check the identifier.",checkRecord)
    records:add_action("last","No return yet","Run a check first.",function() hint("Police Records",records.description) end)
    page:add_toggle("witness","Witness voices","Spoken statements in files 61-72.",false,function(v) voices=v;if not v then stopAudio() end end)
    local function investigate()
        local l=lead()
        if not l then status();return end
        local p=player()
        local dist=distance(p)
        if not dist then return end
        if dist>radius then
            route();gpsLabel()
            hint(sites[l[1]][1],math.floor(dist).." m away, "..heading..". Follow the yellow marker. Press 8 within 40 m on foot.");return
        end
        if call("PED::IS_PED_ON_FOOT","h->b",p)~=true then
            hint("Step out of the vehicle","Press 8 on foot to work the scene.");return
        end
        step+=1;arrived=false;abandon=nil
        progress[active]=step;save()
        local nextLead=lead()
        route();update();refresh()
        statement(active,step-1)
        hint(l[2],l[4]..(if nextLead then " Next stop - "..sites[nextLead[1]][1].."." else " File your finding in F4 > Case Dispatch."))
        begin(p,l[3])
    end
    local function file(i)
        if not active or lead() then status();return end
        local c=cases[active]
        if i~=c.correct then hint("Recheck the evidence",c.answers[i][2]);return end
        last=c.name.." - "..c.answers[i][2]
        if not solved[active] then completed+=1;solved[active]=true end
        progress[active]=1;active=nil;step=1;abandon=nil;clearRoute();save();update()
        endCall("Filed | "..c.name,-29)
        hint("Report filed  "..completed.."/"..#cases,last)
    end
    radio:add_action("request","Request assignment","Receive a timed call or replay your current briefing.",function()
        if active and not lead() then status()
        elseif active then speak(active);hint(label(active),cases[active].brief)
        elseif queue[1] then speak(queue[1]);hint(label(queue[1]),cases[queue[1]].brief)
        else delay=0;enqueue() end
    end)
    local function respond()
        if active then status();return end
        if not queue[1] then delay=0;enqueue();return end
        start(queue[1])
    end
    radio:add_action("respond","Accept","Accept and set GPS, or restore current route.",respond)
    local function decline()
        if active or not queue[1] then return end
        local id=table.remove(queue,1)
        endCall("Declined | "..cases[id].name,-28)
    end
    radio:add_action("pass","Decline","Pass this offer to another unit.",decline)
    radio:add_action("next","Queue another","Queue up to two. Higher priority goes first. Current investigations are never interrupted.",function()
        if not queue[1] then delay=0 end
        enqueue()
    end)
    radio:add_action("filter","Channel","Cycle all, urgent, K9, road and new calls. Clears pending offers.",function()
        if not active then stopAudio() end
        queue={};age=0;delay=10;filter=filter%#filters+1;refresh()
    end)
    radio:add_toggle("auto","Automatic offers","First call in 20 seconds. Switch off when working a separate LPDFR call.",false,function(v)
        auto=v;delay=if queue[1] then 0 else 20
        if not v then queue={};if not active then stopAudio() end;refresh() end
    end)
    radio:add_action("mute","Silence current clip","Briefing and response audio can be disabled in Case Dispatch.",stopAudio)
    for j=1,6 do
        local k=j
        radio:add_action("msg"..k,"Radio log","Replay this transmission.",function()
            local r=history[k]
            if r then speak(r.id);hint(r.text,if cases[r.id] then cases[r.id].brief else "Unit 2-14") end
        end)
    end
    refresh()

    page:add_action("call","Request a new call","While on a case, select this to restore your case waypoint.",function()
        if active then status();return end
        local pool={}
        for i=1,#cases do if not solved[i] then table.insert(pool,i) end end
        start(if #pool==0 then math.random(#cases) else pool[math.random(#pool)])
    end)
    page:add_action("work","Investigate","At the marker, step out of the vehicle and press 8 or use this row.",investigate)
    for i=1,3 do
        local k=i
        page:add_action("note"..i,"Review clue","Replay a statement or read your notes.",function()
            if active and step>k then local l=cases[active].leads[k];statement(active,k);hint(l[2],l[4]) else status() end
        end)
    end
    for i=1,3 do
        local k=i
        page:add_action("answer"..i,"Finding","Choose the finding supported by your evidence.",function() file(k) end)
    end
    page:add_action("book","Next page","Cycle through three pages of 24 files. Your active case stays open.",function()
        fileBase=(fileBase+fileCount)%#cases;update()
    end)
    for i=1,fileCount do
        local k=i
        page:add_action("file"..i,cases[i].name,cases[i].brief,function() start(fileBase+k) end)
    end
    page:add_action("cancel","Stand down","Press twice within five seconds to drop this case.",function()
        if not active then return end
        if abandon then
            stopAudio();relax();clearRoute();progress[active]=1;active=nil;step=1;abandon=nil;arrived=false;save()
            endCall("Stand down",-30)
            hint("Stand down","Case returned to dispatch.")
        else abandon=5 end
        update()
    end)
    page:add_action("controls","Arrest controls","Use the LPDFR command panel for custody.",function()
        hint("Custody","Close F4. Hold right mouse near a stopped person. Choose Cuff and press 3. Use T for backup or transport.")
    end)
    page:add_toggle("voice","Spoken briefings","Local voice clips for new cases.",true,function(v) speech=v;if not v then stopAudio() end end)
    page:add_toggle("motion","Officer movements","Small gestures when stationary and unarmed at a clue.",true,function(v) motion=v;if not v then relax() end end)
    local loadedDraw,kit=pcall(require,"ui_kit_draw")
    if loadedDraw then draw=kit end
    local gameReady,uiGame=pcall(require,"ui_kit_game")
    local measured=false
    local function offerCard(dt,id)
        if not measured and gameReady and draw.set_screen then
            measured=true
            local ok,w,h=pcall(uiGame.screen)
            if ok and w and h then draw.set_screen(w,h) end
        end
        draw.begin_frame(dt)
        local x=draw.width()-516
        local tint=if age>=20 then {255,185,97,1} else {103,230,220,1}
        local white={243,248,255,1}
        draw.rect(x,36,474,144,{11,25,42,.98})
        draw.rect(x,36,474*(1-age/30),5,tint)
        draw.text("PATROL DISPATCH",x+18,51,{size=20,color=tint,bold=true})
        draw.text(tostring(math.ceil(30-age)).." s",x+455,51,{align="right",size=21,color=tint,bold=true})
        draw.text(label(id),x+18,80,{size=26,color=white,bold=true,max_width=436})
        draw.rect(x+16,123,210,40,tint)
        draw.rect(x+238,123,220,40,{42,66,92,1})
        draw.text("]   ACCEPT",x+121,131,{align="center",size=21,color={9,38,51,1},bold=true})
        draw.text("\\   DECLINE",x+348,131,{align="center",size=21,color=white,bold=true})
        draw.end_frame()
    end
    local portable=nil
    local okRadio,radioErr=pcall(function()
        portable=require("patrol_portable").start(bridge,hint,respond,function()
            if active then speak(active);hint(label(active),cases[active].brief)
            elseif queue[1] then decline()
            elseif history[1] then speak(history[1].id);hint("Last transmission",history[1].text)
            else hint("Portable","No calls yet.") end
        end,function()
            return if active then label(active) elseif queue[1] then "Offered "..label(queue[1]) else "Available | "..filters[filter]
        end)
    end)
    if not okRadio then log("Portable unavailable: "..tostring(radioErr)) end
    local canine=nil
    local loaded,err=pcall(function()
        canine=require("patrol_canine").start(bridge,hint,function()
            local l=lead()
            if not l or not l[5] then return nil end
            local d=sites[l[1]]
            return l,d
        end)
    end)
    if not loaded then log("K9 unavailable: "..tostring(err)) end
    update()
    log("Ready / "..#cases.." cases / 8 investigates / pose API "..tostring(pose~=nil))
    local remindReport=active and step==4
    if active then log("Resumed "..cases[active].name.." / step "..step) end
    if vise.on_unload then vise.on_unload(function() stopAudio();relax() end) end
    return function(dt)
        dt=math.min(tonumber(dt) or .016,.25)
        local offered=not active and queue[1]~=nil and delay<=0
        if offered then
            if vise.input.just_pressed(0xDD) then respond()
            elseif vise.input.just_pressed(0xDC) then decline() end
        end
        if portable then
            local ok,why=pcall(portable.tick,dt,offered)
            if not ok then log("Portable paused: "..tostring(why));pcall(portable.stop);portable=nil end
        end
        radioTick(dt)
        if not active and queue[1] and delay<=0 and draw then
            local ok,why=pcall(offerCard,dt,queue[1])
            if not ok then
                log("Using Patrol Inbox: "..tostring(why));draw=nil
                hint(label(queue[1]),"Press ] to accept or backslash to decline.")
            end
        end
        if canine then
            local ok,reason=pcall(canine.tick,dt)
            if not ok then
                log("K9 paused: "..tostring(reason))
                pcall(canine.stop)
                canine=nil
            end
        end
        if gesture then animate(dt) end
        elapsed+=dt
        local pulse=elapsed>=.8
        if pulse then elapsed=0;tracker:tick() end
        if not active then return end
        if abandon then
            abandon-=dt
            if abandon<=0 then abandon=nil;update() end
        end
        if vise.input.just_pressed(0x38) then investigate();return end
        if not pulse then return end
        if remindReport and step==4 and player() then
            remindReport=false
            hint("Report due | "..cases[active].name,"F4 > Case Dispatch. Review the clues and select a finding to unlock new calls.")
        end
        if not lead() then return end
        local p=player()
        if not p then return end
        if resume then route() end
        local d=distance(p)
        if not d then return end
        gpsLabel()
        if d>radius+12 then arrived=false end
        if not arrived and d<=radius then
            arrived=true
            record("On scene | "..sites[lead()[1]][1],-27);speak(-27)
            hint(lead()[2],if lead()[5] then "Optional K9 Unit scan before pressing 8 on foot." else "Stop here. Stand on foot and press 8 to collect a clue.")
        end
    end
end
local bridge=require("menu_bridge").new()
local update=Desk.start(bridge)
local timer=0
bridge:sync(true)
vise.on_tick(function(dt)
    timer-=tonumber(dt) or .016
    if timer<=0 then
        timer=.10
        bridge:poll()
        if bridge:is_dirty() then bridge:sync() end
    end
    update(dt)
end)

