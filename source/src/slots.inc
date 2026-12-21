// Every vehicle mod slot of GTA VI 1.0.2.1 (slot hash and name), from Kerosene's vehicle_parts.txt
// (ACDevkit/Kerosene, read from the game files). A department look is the part in each of these slots.
#pragma once
#include <cstdint>
namespace fleet
{
constexpr uint32_t kAllSlots[] = {
    0x1324C9DAu, // Performance: Engine
    0x3A25339Au, // Performance: Brakes
    0x03BC4FB4u, // Performance: Transmission
    0xE6DE018Fu, // Performance: Suspension
    0xCF237743u, // Performance: Nitrous / Boost
    0xFB1F80FFu, // Performance: Engine Tune
    0x9C0E774Cu, // Performance: Weight
    0x473253EAu, // Performance: Drivetrain
    0xDA2AA669u, // Performance: Induction
    0xBA5DEDEEu, // Performance: Air Intakes
    0x8A4A3454u, // Performance: Race Prep
    0x46E7A30Fu, // Performance: Pro Builds
    0x235E97C9u, // Performance: Air Filter
    0x3BE36A74u, // Performance: Camshafts
    0x21637767u, // Performance: Cooling
    0x895FE9CBu, // Performance: Cylinder Head
    0x3850B474u, // Performance: Performance Exhaust
    0x8A9ADBB6u, // Performance: Exhaust Manifold
    0x53964537u, // Performance: Fuel System
    0x6D5207FAu, // Performance: Ignition
    0x845694EEu, // Performance: Intake Manifold
    0x2B3E2378u, // Performance: Pistons
    0xEFF9F698u, // Performance: Valves
    0x975AC445u, // Wheels & Tires: Rims
    0x70CC453Cu, // Wheels & Tires: Wheel Size
    0x011A656Du, // Wheels & Tires: Wheel Size (Front)
    0xF58F0E57u, // Wheels & Tires: Wheel Size (Rear)
    0x39D5E253u, // Wheels & Tires: Rim Size
    0xC603838Cu, // Wheels & Tires: Rim Size (Front)
    0x8CBB1281u, // Wheels & Tires: Rim Size (Rear)
    0xAFF34718u, // Wheels & Tires: Wheel Width
    0x5B3D6626u, // Wheels & Tires: Wheel Width (Front)
    0x3E67C803u, // Wheels & Tires: Wheel Width (Rear)
    0x22102152u, // Wheels & Tires: Camber
    0xF75A745Au, // Wheels & Tires: Camber (Front)
    0x96C92330u, // Wheels & Tires: Camber (Rear)
    0x2709D15Cu, // Wheels & Tires: Track Width
    0x45331854u, // Wheels & Tires: Track Width (Front)
    0x7C20A488u, // Wheels & Tires: Track Width (Rear)
    0x6132676Bu, // Wheels & Tires: Rim Offset
    0x53C722E4u, // Wheels & Tires: Rim Offset (Front)
    0x3DB98196u, // Wheels & Tires: Rim Offset (Rear)
    0x8B99C9BCu, // Wheels & Tires: Wheel Spacing
    0xE2CC7268u, // Wheels & Tires: Wheel Spacing (Front)
    0x79259AC6u, // Wheels & Tires: Wheel Spacing (Rear)
    0x5DABD1FEu, // Wheels & Tires: Ride Height (Front)
    0xD2BA6A19u, // Wheels & Tires: Ride Height (Rear)
    0x90C4FF07u, // Wheels & Tires: Tires
    0x113E14BBu, // Wheels & Tires: Tires (Rear)
    0x17937B6Au, // Wheels & Tires: Tire Sidewall
    0x892F1B11u, // Wheels & Tires: Tire Tread
    0x40665BB5u, // Wheels & Tires: Tire Grip
    0xBCBDA116u, // Wheels & Tires: Tire Removal
    0x1E262ED5u, // Wheels & Tires: Tire Lettering
    0x07BE9004u, // Wheels & Tires: Center Caps
    0x9A861297u, // Wheels & Tires: Rim Cap Stickers
    0x607F6345u, // Wheels & Tires: Rim Livery
    0xE3BFB1ACu, // Wheels & Tires: Rim Colorway
    0x9377C44Bu, // Wheels & Tires: Factory Rims
    0x69916BD7u, // Wheels & Tires: Rim Paint Type
    0x814A6407u, // Wheels & Tires: Brake Discs
    0xE2F7859Bu, // Wheels & Tires: Calipers
    0xDDB76582u, // Wheels & Tires: Caliper Stickers
    0xEC1EC086u, // Wheels & Tires: Caliper Angle (Front)
    0x13A1A102u, // Wheels & Tires: Caliper Angle (Rear)
    0x7280F71Fu, // Wheels & Tires: Brake Sets
    0xFDB508CBu, // Paint & Wraps: Primary Paint
    0x96853611u, // Paint & Wraps: Secondary Paint
    0x5A3D8325u, // Paint & Wraps: Pearlescent / Third Paint
    0xE2A9482Fu, // Paint & Wraps: Fourth Paint
    0xCA4430C4u, // Paint & Wraps: Fifth Paint
    0x6111A819u, // Paint & Wraps: Primary Premix
    0x0EE0D415u, // Paint & Wraps: Secondary Premix
    0xAF7C31ECu, // Paint & Wraps: Third Premix
    0x6B7CD98Du, // Paint & Wraps: Fourth Premix
    0xFCC27E2Bu, // Paint & Wraps: Fifth Premix
    0x45080836u, // Paint & Wraps: Factory Paint
    0x1B060A0Cu, // Paint & Wraps: Paint Type
    0x805D8F10u, // Paint & Wraps: Livery / Wrap
    0x46268FEEu, // Paint & Wraps: Livery Layer 2
    0xD2D6ADDCu, // Paint & Wraps: Trim
    0xCA4AD6F8u, // Paint & Wraps: Stickers
    0x22C10B34u, // Paint & Wraps: Sticker
    0xFA976E8Fu, // Paint & Wraps: Partner Tags
    0x316CE5E1u, // Paint & Wraps: Boat Name
    0x1A98695Du, // Paint & Wraps: Boat Number
    0xCBA0B672u, // Paint & Wraps: Boat Number Removal
    0x578DE5E6u, // Paint & Wraps: Sign Colour
    0x0DE015EAu, // Paint & Wraps: Emergency Number
    0xD73595A6u, // Paint & Wraps: Flight Number
    0x2F888063u, // Paint & Wraps: Taxi Number
    0x9DC13F7Cu, // Paint & Wraps: Train Number
    0x62193769u, // Paint & Wraps: Bus Route Signs
    0x87367F06u, // Paint & Wraps: Dealer Window Banner
    0x6C5A65DFu, // Paint & Wraps: Dealer Price Sticker
    0x0E13A5CBu, // Paint & Wraps: Dealer Window Sticker
    0xA8729566u, // Paint & Wraps: Headlight Stickers
    0x39352203u, // Paint & Wraps: Outboard Stickers
    0x7FB0F9CCu, // Paint & Wraps: Train Route Signs
    0x655AFDAEu, // Paint & Wraps: Truck Back Stickers
    0x573F2FF0u, // Paint & Wraps: Warning Stickers
    0x5D86BFB4u, // Paint & Wraps: L Plate
    0xB341236Fu, // Paint & Wraps: Side Window Stickers
    0xAE6293FDu, // Paint & Wraps: Windscreen Stickers
    0x574AC2CDu, // Paint & Wraps: Rear Window Stickers
    0x6AE72F96u, // Paint & Wraps: Sun Strip
    0x9128A436u, // Paint & Wraps: Rear Window Decal (Pickup)
    0x12E67559u, // Paint & Wraps: Rear Window Decal (Small)
    0x9D8534A4u, // Paint & Wraps: Rear Window Decal (Medium)
    0x90F3C780u, // Paint & Wraps: Rear Window Decal (Large)
    0x24976C6Bu, // Paint & Wraps: Rear Window Decal (Full)
    0x129C95B7u, // Paint & Wraps: Bike Colorway
    0xF7BA2819u, // Paint & Wraps: Bike Engine Colorway
    0xA111027Au, // Paint & Wraps: Bike Exhaust Colorway
    0x19B52CA7u, // Paint & Wraps: Bike Trim Colorway
    0xEE4632B2u, // Paint & Wraps: Boat Paint Layout
    0x32E44EFBu, // Paint & Wraps: Aero Cover Stickers
    0x2B768E01u, // Paint & Wraps: Badge Stickers
    0x97B2584Cu, // Paint & Wraps: Spoiler Stickers
    0xD1588A4Au, // Paint & Wraps: Sticker Pack
    0x659DA09Bu, // Body: Hood
    0xB55E9119u, // Body: Trunk
    0xE7A4B1F5u, // Body: Front Bumper
    0x8D48FD33u, // Body: Rear Bumper
    0xA0E3AB7Fu, // Body: Side Skirts
    0x8CB81681u, // Body: Spoiler
    0xEF9F3DC2u, // Body: Fenders
    0xBC96A7E5u, // Body: Roof
    0x87C4912Bu, // Body: Doors
    0xF6A0EA1Cu, // Body: Aero
    0xEE6777A4u, // Body: Aerials
    0x7057084Cu, // Body: Bull Bars
    0x661831ADu, // Body: Snorkel
    0x8D608FF1u, // Body: Towing
    0x1C9DD6FEu, // Body: Truck Bed
    0xD450D996u, // Body: Cargo
    0x6A3DB192u, // Body: Curb Feelers
    0x3F7F3587u, // Body: Badges
    0xA49E0F7Du, // Body: Plaques
    0x80116E55u, // Body: Exhaust
    0x2A1B3FE0u, // Body: Exhaust Flames
    0x232D2B5Fu, // Body: Exterior Props
    0x63E56DDFu, // Body: Bodywork
    0xA657751Cu, // Body: Chassis
    0x11AF89BAu, // Body: Styling
    0xBF7DCC43u, // Body: Windows
    0xE03DFE17u, // Body: Factory Suspension
    0x5A6D7716u, // Body: Factory Truck Bed
    0x1E614435u, // Lights: Headlights
    0x439FDDACu, // Lights: Rim Lights
    0x253270ABu, // Lights: Roof Lights
    0x4149E54Fu, // Lights: Bed Lights
    0x1EAD7C99u, // Lights: Headlight Tint
    0x95786AEBu, // Lights: Tail Light Tint
    0xA3F3538Au, // Lights: Searchlight
    0x75139CD6u, // Windows & Interior: Window Tint (Front)
    0x1466F110u, // Windows & Interior: Windscreen Tint
    0x312AAB15u, // Windows & Interior: Window Tint (Rear)
    0x40C38113u, // Windows & Interior: Rear Windscreen Tint
    0x8148C386u, // Windows & Interior: Window Tint Layout
    0xA008B82Cu, // Windows & Interior: Window Tint 1
    0x8ECA95B0u, // Windows & Interior: Window Tint 2
    0xA6C3459Du, // Windows & Interior: Window Tint 3
    0x8FA5BFC6u, // Windows & Interior: Factory Window Tint
    0x216993EAu, // Windows & Interior: Interior
    0xF977AF0Du, // Windows & Interior: Seats
    0x74D5E091u, // Windows & Interior: Steering Wheel
    0x6EFC5677u, // Windows & Interior: Steering Wheel Stickers
    0x4C41A65Eu, // Windows & Interior: Steering Rack
    0x172FEB5Au, // Windows & Interior: Speakers
    0x6E24E5B7u, // Windows & Interior: Radio
    0xAC89920Du, // Windows & Interior: Interior Props
    0xFC3062ECu, // Windows & Interior: Door Props
    0x3C382D35u, // Windows & Interior: Engine Bay Colorway
    0xFB653F49u, // Windows & Interior: Engine Bay Layout
    0x7E462AECu, // Windows & Interior: Interior Colorway
    0x3957BE3Fu, // Windows & Interior: Interior Layout
    0x8C570222u, // Police & Emergency: Tracker
    0x290F4879u, // Police & Emergency: Sirens
    0x89FF4ACFu, // Police & Emergency: Interior Sirens
    0x3DF45510u, // Police & Emergency: Light Bar
    0x6BB95519u, // Police & Emergency: Siren Sound
    0xA622A940u, // Plates: Plate Text
    0x5F2AC772u, // Plates: Plate Style
    0xDCCA0177u, // Advanced: Animscript Boat Radar
    0x6DA00764u, // Advanced: Animscript Boat Wind
    0xEEBEF1A2u, // Advanced: Damage Scale
    0x18824E6Bu, // Advanced: Dirt
    0x3BA81545u, // Advanced: Flag
    0x3BE4D2CCu, // Advanced: Rental
    0xF634926Du, // Advanced: Spec Level
    0xC120C701u, // Advanced: Taxi Ads Anim
    0xC6475E18u, // Advanced: Taxi Ads Disable Slots
    0xD71712C2u, // Advanced: Taxi Ads Static
    0x75939B79u, // Advanced: Wear
    0x5F826643u, // Advanced: Wear Lock
};
}
