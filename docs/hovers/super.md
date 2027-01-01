The module around the `module` block it is written in.

```kirby
fun rate(): f64 = 0.1;

module summer {
    pub fun rate(): f64 = super::rate() * 2.0;
}
```
