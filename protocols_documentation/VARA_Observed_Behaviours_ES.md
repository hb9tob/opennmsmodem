# VARA HF 4.9.3 y VARA FM 4.4.3: comportamientos observados en el aire

Addendum a *VARA HF y VARA FM, Interfaz aérea* y *VARA HF y VARA FM, Interfaz de red con el host*. Recoge lo que hacen los programas
originales en las situaciones siguientes, tal como las ve el banco de interoperabilidad de opennmsmodem contra VARA HF 4.9.3 y VARA FM 4.4.3 bajo Wine.
Completa las dos especificaciones y no cambia nada de ellas. Versión en inglés: `VARA_Observed_Behaviours.md`.

## 1. HF: dos tramas de datos en un turno

- Tras más de cinco respuestas `ACK STAY` consecutivas (código de control 1) el emisor puede poner dos tramas de datos en un turno. Ningún campo lo
  anuncia: el receptor encuentra la segunda trama buscando después de la primera.
- Cuando la segunda trama no se decodifica, VARA guarda silencio en ese turno. Una `ACK REQ` posterior (código de control 12 o 13) se responde con el
  código obsoleto de la primera trama, `ACK STAY`, de modo que el emisor no puede saber qué trama se perdió.
- Por eso opennmsmodem envía dos tramas solo mientras la SNR que informa el par supere en 30 dB el umbral del nivel actual (los umbrales son los de la
  Tabla 5 de la especificación de interfaz aérea), y una trama en caso contrario.
- El código de control 43 lo comparten `REJECT` y la tercera respuesta del modo de 2750 Hz; el contexto decide cuál es.

## 2. FM: preámbulo de las tramas de control

- El preámbulo de una trama de control tiene como máximo 28 filas. El receptor informa de las filas que necesitó (informes de preámbulo, sección 13 de la
  especificación de interfaz aérea) y el emisor puede acortar el siguiente preámbulo hasta una fila.
- VARA FM se rinde tras unas cuatro `ACK REQ` sin respuesta e informa `DISCONNECTED`. Por eso un preámbulo corto que el par perdió no se repite corto: la
  tercera trama de control idéntica, y toda `ACK REQ`, van con las 28 filas completas, y también las tramas de datos que siguen a una transmisión sin confirmar.

## 3. Puerto de datos

- VARA FM puede aceptar una escritura completa en el puerto de datos, informar de una cola vacía (`BUFFER 0`) justo después y no enviarla nunca (344 bytes en
  algunas ejecuciones, 12000 bytes una vez). El flujo del par se salta exactamente esa escritura. Un host que necesite todos los bytes debe comparar lo que llega
  con lo que envió.

## 4. Velocidad

- El emisor no elige la velocidad: cada VARA la decide a partir de la SNR que mide y puede saltarse niveles en ambos sentidos, de modo que un enlace puede no
  informar nunca de algunos niveles de su modo.
- En un cable de audio virtual entre dos procesos de Wine la SNR no pasa de unos 38 dB. Los niveles más altos de FM wide no se alcanzan ahí.
- Con un ruido que VARA no puede decodificar, también ignora las respuestas de la otra estación y el enlace se corta. Es una propiedad del canal, no un fallo de
  ninguno de los módems.
