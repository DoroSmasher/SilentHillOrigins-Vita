"""What goes into the pack. A model = one PS2 package converted; 'aliases' = other package names whose PSP model is
the same (same PSP textures and skeleton: the Vita can not tell them apart, one PS2 model serves them).
Batch 1 (2026-11-30): Travis's costumes, Travis with Alessa, the same-skeleton enemies, the weapons whose PS2
model is better (PS2_VS_PSP_CHARACTERS.md, items: triangles x1.15 or more)."""

COSTUMES = ['', 'Ambassador', 'Brawler', 'Butcher', 'Cartographer', 'Collector', 'Dog', 'Explorer', 'Fireman',
            'LonelyMoon', 'Shooter', 'Sprinter', 'Stalker', 'Vincent', 'Weapons']

# the builder's choices (sho_builder.py --ps2, make_ps2_pack.py --groups): every model is in exactly one group
GROUPS = {'travis': 'PS2 Travis and weapons', 'monsters': 'PS2 monsters'}


def group(entry):
    """'monsters' for an enemy, 'travis' for Travis, his costumes, Travis with Alessa and the weapons"""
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

# the next batches (not converted yet; what each still needs: README / the report)
LATER = {
    'bosses': ['CEnemyBehaviour.Butcher', 'CIGCCharacter.Butcher', 'CEnemyBehaviour.Caliban', 'CEnemyBehaviour.CalibanBoss',
               'CEnemyBehaviour.CarrionMother', 'CEnemyBehaviour.2Back', 'CEnemyBehaviour.2BackNoTNF', 'CIGCCharacter.2Back',
               'CEnemyBehaviour.SadDaddy', 'CEnemyBehaviour.SadDaddyTongue', 'CEnemyBehaviour.Carrion', 'CEnemyBehaviour.InvisibleMan'],
    'cutscene': ['CIGCCharacter.Lisa', 'CIGCCharacter.Dahlia', 'CIGCCharacter.DahliaVisible', 'CIGCCharacter.Alessa',
                 'CIGCCharacter.AlessaRoad', 'CIGCCharacter.CharredAlessa', 'CIGCCharacter.CharredAlessa2', 'CIGCCharacter.Kaufman',
                 'CIGCCharacter.DrGrady', 'CIGCCharacter.DrGradyWithRope', 'CIGCCharacter.TravisMirror', 'CIGCCharacter.YoungTravis'],
}
