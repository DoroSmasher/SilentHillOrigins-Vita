"""What goes into the pack. A model = one PS2 package converted; 'aliases' = other package names whose PSP model is
the same (same PSP textures and skeleton: the Vita can not tell them apart, one PS2 model serves them).
Batch 1 (2026-11-30): Travis's costumes, Travis with Alessa, the same-skeleton enemies, the weapons whose PS2
model is better (PS2_VS_PSP_CHARACTERS.md, items: triangles x1.15 or more)."""

COSTUMES = ['', 'Ambassador', 'Brawler', 'Butcher', 'Cartographer', 'Collector', 'Dog', 'Explorer', 'Fireman',
            'LonelyMoon', 'Shooter', 'Sprinter', 'Stalker', 'Vincent', 'Weapons']

# the builder's choices (sho_builder.py --ps2, make_ps2_pack.py --groups): every model is in exactly one group
GROUPS = {'travis': 'PS2 Travis and weapons', 'monsters': 'PS2 monsters', 'cutscene': 'PS2 cutscene characters'}


def group(entry):
    """'cutscene' for the cutscene characters (kind 'igc'), 'monsters' for an enemy, 'travis' for Travis, his
    costumes, Travis with Alessa and the weapons"""
    if entry['kind'] == 'igc': return 'cutscene'
    return 'monsters' if entry['package'].startswith('CEnemyBehaviour.') else 'travis'


BATCH1 = (
    [{'package': 'CPlayerBehaviour.Travis' + c, 'kind': 'travis'} for c in COSTUMES]
    + [{'package': 'CPlayerBehaviour.TravisWithAlessa' + c, 'kind': 'skinned'} for c in COSTUMES]
    + [{'package': 'CEnemyBehaviour.PsychoNurse', 'kind': 'skinned', 'aliases': ['CIGCCharacter.Nurse']},
       {'package': 'CEnemyBehaviour.PsychoNurseSan', 'kind': 'skinned'},
       {'package': 'CEnemyBehaviour.Momma', 'kind': 'skinned'},
       # the PSP's StraightJacketBoss is the plain EN_SJ (same textures): the PS2 boss model (its own GUID) is not used
       {'package': 'CEnemyBehaviour.StraightJacket', 'kind': 'skinned', 'aliases': ['CEnemyBehaviour.StraightJacketBoss']},
       {'package': 'CEnemyBehaviour.StraightJacketAlt', 'kind': 'skinned'},
       {'package': 'CEnemyBehaviour.Flauros', 'kind': 'skinned'},
       {'package': 'CEnemyBehaviour.Ariel', 'kind': 'skinned'}]
    # guns: skinned (6 nodes) and rigid (no skin)
    + [{'package': 'CInventoryItemDef.' + n, 'kind': 'skinned'} for n in ('M1911Pistol', 'Magnum', 'TargetPistol')]
    + [{'package': 'CInventoryItemDef.' + n, 'kind': 'rigid'} for n in ('AK47', 'Shotgun', 'Rifle')]
    # hand weapons with a better PS2 model (skinned breakables, one weight a vertex)
    + [{'package': 'CInventoryItemDef.' + n, 'kind': 'skinned'} for n in (
        'Baton', 'Bottle', 'ButchersGreatSword', 'ButchersKnife', 'CurtainWeights', 'CutThroatRazor', 'FilingCabinet',
        'Lamp', 'LightStand', 'LonelyMoonGauntlets', 'MeatCleaver', 'TV')]
)

# bosses and the other enemies (2026-11-30), group monsters. Aliases: packages whose PSP model is the same (the same PSP
# textures and skeleton): IGC.Butcher and IGC.2Back are the enemies' models in the cutscenes, CalibanBoss is Caliban.
# 2Back's (10003) and SadDaddy's (10003, 50) extra PS2 bones carry no vertex: kept as extra bones like Travis with
# Alessa's (12 of his 15 carry none either), they change nothing drawn. Carrion and CarrionMother share en_CA_06 / en_CA_09
# (32 bones both): those meshes follow the model drawn at their place (cam6).
BOSSES = [
    {'package': 'CEnemyBehaviour.Butcher', 'kind': 'skinned', 'aliases': ['CIGCCharacter.Butcher']},
    {'package': 'CEnemyBehaviour.Caliban', 'kind': 'skinned', 'aliases': ['CEnemyBehaviour.CalibanBoss']},
    {'package': 'CEnemyBehaviour.CarrionMother', 'kind': 'skinned'},
    {'package': 'CEnemyBehaviour.Carrion', 'kind': 'skinned'},
    {'package': 'CEnemyBehaviour.2Back', 'kind': 'skinned', 'aliases': ['CEnemyBehaviour.2BackNoTNF', 'CIGCCharacter.2Back']},
    {'package': 'CEnemyBehaviour.SadDaddy', 'kind': 'skinned'},
    {'package': 'CEnemyBehaviour.InvisibleMan', 'kind': 'skinned'},
]
BATCH1 = BATCH1 + BOSSES

# the cutscene characters (2026-11-30, group cutscene, kind 'igc': ps2_pack/igc.py): re-rigged on the PS2 (fingers,
# face bones: Lisa +25, Dahlia +22, Alessa +21, Kaufman +10), moved by the PS2 IGC streams, their faces by the
# cutscenes' PS2 face animations. Aliases: the same PSP model (textures and skeleton) in another package.
# Not here: TravisMirror (the PSP Travis's textures and 43 bones: the Vita can not tell it from Travis, it is drawn as
# the PS2 Travis); IGC.Butcher, IGC.2Back, IGC.Nurse (the monsters' models, group monsters).
CUTSCENE = [
    {'package': 'CIGCCharacter.Kaufman', 'kind': 'igc'},
    {'package': 'CIGCCharacter.Lisa', 'kind': 'igc'},
    {'package': 'CIGCCharacter.Alessa', 'kind': 'igc', 'aliases': ['CIGCCharacter.AlessaRoad']},
    {'package': 'CIGCCharacter.Dahlia', 'kind': 'igc', 'aliases': ['CIGCCharacter.DahliaVisible']},
    {'package': 'CIGCCharacter.CharredAlessa', 'kind': 'igc', 'aliases': ['CIGCCharacter.CharredAlessa2']},
    {'package': 'CIGCCharacter.DrGrady', 'kind': 'igc'},
    {'package': 'CIGCCharacter.DrGradyWithRope', 'kind': 'igc'},
    {'package': 'CIGCCharacter.YoungTravis', 'kind': 'igc'},
]
BATCH1 = BATCH1 + CUTSCENE

# the next batches (not converted yet; what each still needs: README / the report)
LATER = {
    # SadDaddy's tongue: the PS2 tongue is another rig (15 nodes against 10: at the bind pose its chain is 3.5 times the
    # PSP's; in the animations the PSP stretches bones 2-5 by their keys where the PS2 has 4 more bones): on the PSP
    # skeleton the PS2 mesh folds back. It needs the whole tongue moved by the PS2 animations (not done; the same
    # triangles, only its texture is better). Until then the game's PSP tongue (its name SD_Tongue is the tongue's alone).
    'bosses': ['CEnemyBehaviour.SadDaddyTongue'],
    # the cutscene characters' edits that differ between the versions (the PS2 keys could be re-timed onto the PSP time
    # line: IGC_7, IGC_13, IGC_3, IGC_9b) and Travis's own PS2 cutscene face (.Face.Travis.dma): after the Vita test
    'cutscene': [],
}
