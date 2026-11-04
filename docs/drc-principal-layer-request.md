# Request: where technical layers come in the canonical layer sequence

**Answered.** `PCB File Format.md` now lists every layer's canonical ID, and the check follows it: `F.Mask` comes
before `B.Cu` and every inner layer, so the pad in Q1 is not reported.

Thank you for saying that technical layers take part in choosing a pad's principal layer. `PCB File Format.md`
gives the canonical numeric layer-ID sequence among copper layers, `F.Cu`, `B.Cu`, then `In1.Cu` through
`In30.Cu`, but not where `F.Mask`, `B.Mask`, `F.Paste`, `B.Paste`, `F.Adhes`, `B.Adhes`, `F.SilkS` and the
other technical layers come among them. Its `Layers` section says the numeric IDs in a board's layer table are no
stable identity, the fixtures we have use two numberings, and a disabled copper layer, which is what
`item_on_disabled_layer` asks about, has no entry in the table to give it an ID.

**Q1. What is the whole sequence?** Please list every layer a pad can name in canonical order, or give each its
canonical ID. It decides `item_on_disabled_layer` for a surface pad naming a disabled inner copper layer and a
technical layer, such as `(layers "In1.Cu" "F.Mask")` on a board without `In1.Cu`: reported if `In1.Cu` comes
first, not if `F.Mask` does.
*Now: technical layers come after all copper, so such a pad is reported. A pad naming only technical layers has one
of those as its principal layer, so is not.*
