# Exercício Programa - Eternity II MPI
Programa paralelo para resolver pequenas instância do quebra-cabeça eternity II através de backtracking recursivo, paralelizado através da troca de mensagens entre processos MPI.

## Compilação
<pre>mpicc solver.c -o solver</pre>

## Execução
<pre>mpirun ./solver < input/INPUT_FILE</pre>
A flag `-np` é utilizada para definir o número de processor a ser utilizado pelo programa. Caso seja passado o valor 1, o programa sera executado em uma versão sequêncial.

## Medição de tempo
A medição de tempo utilizada nos testes pode ser habilitada ao alterar a constante TIME para 1 no código fonte. O tempo é cronometrado a partir do inicio da resolução até o momento em que o resultado é retornado.
