"""Longblade geometry measured from the fitted UE5 palm and the 1.6 cm grip."""
# Translation in centimetres, quaternion in Unreal's XYZW order.
MOUNT = ((-5.956236, 2.911229, 0.), (-.054650605, .535204974, -.073199404, .839768298))
STOW = ((.034044, -16.273218, 0.), (.04479526, -.38005295, .10958396, .91735734))
# Same rigid transform used by CalistaWeaponGeometry.mount for the sheathed variant.
SHEATH_FRAME = ((25.933337, -3.324891, -14.983548), (.00292879, .21608873, .01565063, .97624389))
PRIMARY = ((-4.170585, 1.700435, .587731), (-.827677433, .005467421, .228960252, .512344979))
SUPPORT = ((5.806931, -2.454386, 0.), (.26971655, -.76303188, .12286467, .57440370))
GRIP_SPACING = 14.
# Grip centre in spine_05 space, as a fraction of upper arm + forearm.
# The standing guard keeps both elbows bent. Locomotion owns the feet.
READY_GRIP_REACH = (-.44, .72, 0.)
TIP = (-155.257906, .684371, 25.632)
